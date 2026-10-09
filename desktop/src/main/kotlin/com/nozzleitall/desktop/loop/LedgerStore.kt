package com.nozzleitall.desktop.loop

import net.jamesjennison.klippercompanion.Confidence
import net.jamesjennison.klippercompanion.LedgerEntry
import net.jamesjennison.klippercompanion.LedgerReading
import net.jamesjennison.klippercompanion.LedgerSource
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlin.math.abs

/**
 * The ledger on disk, and the record of what has reached Spoolman. Spoolman's `/use` call adds every time it is called, so this is what
 * stops a print being counted twice: an entry is only ever sent from PENDING, is marked ATTEMPTED (with the spool's remaining weight
 * before) *before* the call, and WRITTEN only when Spoolman answered. A reply that never arrives leaves ATTEMPTED; the next flush reads the
 * spool again and decides from the numbers whether the write landed.
 */
enum class WriteState { PENDING, ATTEMPTED, WRITTEN, SKIPPED, NEEDS_REVIEW }

data class StoredEntry(val entry: LedgerEntry, val state: WriteState, val remainingBefore: Double? = null, val remainingAfter: Double? = null, val review: String? = null)

class LedgerStore(private val file: File) {
    private val runs = LinkedHashMap<String, MutableList<StoredEntry>>()
    private val names = HashMap<String, String>()

    init { load() }

    fun entries(): List<StoredEntry> = runs.values.flatten()
    fun entriesOf(runId: String): List<StoredEntry> = runs[runId].orEmpty()

    /** Adds a run's entries; a run id already present is left alone (so recording the same finished print twice is harmless). Entries with no spool bound are SKIPPED. */
    @Synchronized fun record(runId: String, name: String, entries: List<LedgerEntry>): Boolean {
        if (runId in runs) return false
        runs[runId] = entries.map { StoredEntry(it, if (it.spoolId == null) WriteState.SKIPPED else WriteState.PENDING) }.toMutableList()
        names[runId] = name; save(); return true
    }

    @Synchronized fun update(runId: String, tool: Int, change: (StoredEntry) -> StoredEntry) {
        val list = runs[runId] ?: return
        val i = list.indexOfFirst { it.entry.tool == tool }; if (i < 0) return
        list[i] = change(list[i]); save()
    }

    private fun save() {
        val root = JSONObject().put("runs", JSONArray(runs.map { (id, list) ->
            JSONObject().put("runId", id).put("name", names[id] ?: "").put("entries", JSONArray(list.map { e ->
                val x = e.entry
                JSONObject().put("tool", x.tool).putOpt("lane", x.lane).putOpt("spoolId", x.spoolId).put("grams", x.grams).put("basis", x.basis.name)
                    .put("confidence", x.confidence.name).putOpt("note", x.note).put("state", e.state.name).putOpt("remainingBefore", e.remainingBefore)
                    .putOpt("remainingAfter", e.remainingAfter).putOpt("review", e.review)
                    .put("readings", JSONArray(x.readings.map { r -> JSONObject().put("source", r.source.name).put("grams", r.grams) }))
            }))
        }))
        file.parentFile?.mkdirs()
        val tmp = File(file.parentFile, file.name + ".part")
        tmp.writeText(root.toString(1))
        Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING)
    }

    private fun load() {
        if (!file.isFile) return
        val root = runCatching { JSONObject(file.readText()) }.getOrNull() ?: return
        val arr = root.optJSONArray("runs") ?: return
        for (i in 0 until arr.length()) {
            val r = arr.getJSONObject(i); val id = r.getString("runId"); names[id] = r.optString("name")
            val list = mutableListOf<StoredEntry>(); val es = r.optJSONArray("entries") ?: JSONArray()
            for (j in 0 until es.length()) {
                val e = es.getJSONObject(j)
                fun d(f: String) = if (e.has(f) && !e.isNull(f)) e.getDouble(f) else null
                fun s(f: String) = if (e.has(f) && !e.isNull(f)) e.getString(f) else null
                val readings = e.optJSONArray("readings")?.let { a -> (0 until a.length()).map { k -> a.getJSONObject(k).let { LedgerReading(LedgerSource.valueOf(it.getString("source")), it.getDouble("grams")) } } }.orEmpty()
                list += StoredEntry(LedgerEntry(id, e.getInt("tool"), s("lane"), s("spoolId"), e.getDouble("grams"), LedgerSource.valueOf(e.getString("basis")),
                    Confidence.valueOf(e.getString("confidence")), readings, s("note")), WriteState.valueOf(e.getString("state")), d("remainingBefore"), d("remainingAfter"), s("review"))
            }
            runs[id] = list
        }
    }
}

/** Sends a store's PENDING entries to Spoolman once each. See [LedgerStore]. */
object LedgerWriter {
    const val EPSILON_G = 0.05

    data class Report(val written: Int, val retryable: Int, val needsReview: Int)

    fun flush(store: LedgerStore, spoolman: SpoolmanHttp): Report {
        var written = 0
        for (s in store.entries()) {
            val e = s.entry; val spool = e.spoolId ?: continue
            var state = s
            if (state.state == WriteState.ATTEMPTED) state = reconcile(store, spoolman, state) ?: continue
            if (state.state != WriteState.PENDING) continue
            val before = spoolman.remainingOf(spool) ?: continue // unreachable: nothing was attempted, try again later
            store.update(e.runId, e.tool) { it.copy(state = WriteState.ATTEMPTED, remainingBefore = before) }
            when (val r = spoolman.recordUse(spool, e.grams)) {
                is SpoolmanHttp.UseResult.Recorded -> { store.update(e.runId, e.tool) { it.copy(state = WriteState.WRITTEN, remainingAfter = r.remainingG) }; written++ }
                is SpoolmanHttp.UseResult.Failed -> reconcile(store, spoolman, store.entriesOf(e.runId).first { it.entry.tool == e.tool })
                    ?.let { if (it.state == WriteState.WRITTEN) written++ }
            }
        }
        val all = store.entries()
        return Report(written, all.count { it.state == WriteState.PENDING || it.state == WriteState.ATTEMPTED }, all.count { it.state == WriteState.NEEDS_REVIEW })
    }

    /** An ATTEMPTED entry whose answer was lost: read the spool and decide from its weight. Null means Spoolman couldn't be read (stays ATTEMPTED). */
    private fun reconcile(store: LedgerStore, spoolman: SpoolmanHttp, s: StoredEntry): StoredEntry? {
        val e = s.entry; val before = s.remainingBefore ?: return null
        val now = spoolman.remainingOf(e.spoolId ?: return null) ?: return null
        val next = when {
            abs(now - (before - e.grams)) <= EPSILON_G -> s.copy(state = WriteState.WRITTEN, remainingAfter = now)
            abs(now - before) <= EPSILON_G -> s.copy(state = WriteState.PENDING)
            else -> s.copy(state = WriteState.NEEDS_REVIEW, review = "Spoolman now reads ${"%.2f".format(now)} g; expected ${"%.2f".format(before)} g (not written) or ${"%.2f".format(before - e.grams)} g (written). The spool was changed meanwhile; check it.")
        }
        store.update(e.runId, e.tool) { next }
        return next
    }
}
