package com.nozzleitall.desktop.loop

import com.nozzleitall.printer.PrinterState
import com.nozzleitall.printer.PrinterStatus
import net.jamesjennison.klippercompanion.AfcLaneWeights
import net.jamesjennison.klippercompanion.LaneWeight
import net.jamesjennison.klippercompanion.LedgerBuilder
import net.jamesjennison.klippercompanion.LedgerEntry
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption

/** The adapter's `afc.lane-weights` status extension (see adapter-paxx `FilamentLanes.laneWeights`) as [LaneWeight]s. */
object LaneWeightsExt {
    const val KEY = "afc.lane-weights"

    fun fromStatus(status: PrinterStatus?): List<LaneWeight> =
        (status?.extensions?.get(KEY) as? List<*>).orEmpty().mapNotNull { it as? Map<*, *> }.mapNotNull { m ->
            val w = (m["weightG"] as? Number)?.toDouble() ?: return@mapNotNull null
            LaneWeight(m["lane"] as? String ?: return@mapNotNull null, (m["tool"] as? Number)?.toInt(), w, (m["initialG"] as? Number)?.toDouble(),
                (m["odometerMm"] as? Number)?.toDouble(), null, null)
        }
}

/**
 * One print's ledger entry, from the lane weights at its start and end. The starting reading is written to disk when the run begins, so a
 * restart of the app in the middle of a print loses nothing; [finish] builds the entries, records them in the [LedgerStore] (once per run id)
 * and clears the run. Flushing to Spoolman is [LedgerWriter]'s job, separately, so a Spoolman outage never loses a print.
 */
class RunRecorder(private val store: LedgerStore, private val currentFile: File) {
    class Run(val id: String, val name: String, val planGPerTool: List<Double>, val spoolIdByTool: Map<Int, String>, val before: List<LaneWeight>)

    fun current(): Run? {
        if (!currentFile.isFile) return null
        val o = runCatching { JSONObject(currentFile.readText()) }.getOrNull() ?: return null
        fun d(x: JSONObject, f: String) = if (x.has(f) && !x.isNull(f)) x.getDouble(f) else null
        val before = o.optJSONArray("before")?.let { a -> (0 until a.length()).map { a.getJSONObject(it) }.map { x ->
            LaneWeight(x.getString("lane"), if (x.has("tool") && !x.isNull("tool")) x.getInt("tool") else null, x.getDouble("weightG"), d(x, "initialG"), d(x, "odometerMm"), null, null) } }.orEmpty()
        val plan = o.optJSONArray("plan")?.let { a -> (0 until a.length()).map { a.getDouble(it) } }.orEmpty()
        val spools = o.optJSONObject("spools")?.let { s -> s.keySet().associate { it.toInt() to s.getString(it) } }.orEmpty()
        return Run(o.getString("id"), o.optString("name"), plan, spools, before)
    }

    /** Starts a run unless one is already in progress (returns that one). Needs lane weights: a printer without them has no run to record here. */
    fun begin(id: String, name: String, planGPerTool: List<Double>, spoolIdByTool: Map<Int, String>, before: List<LaneWeight>): Run? {
        current()?.let { return it }
        if (before.isEmpty()) return null
        val o = JSONObject().put("id", id).put("name", name).put("plan", JSONArray(planGPerTool))
            .put("spools", JSONObject().also { s -> spoolIdByTool.forEach { (t, v) -> s.put(t.toString(), v) } })
            .put("before", JSONArray(before.map { b -> JSONObject().put("lane", b.lane).putOpt("tool", b.tool).put("weightG", b.weightG).putOpt("initialG", b.initialG).putOpt("odometerMm", b.odometerMm) }))
        currentFile.parentFile?.mkdirs()
        val tmp = File(currentFile.parentFile, currentFile.name + ".part"); tmp.writeText(o.toString(1))
        Files.move(tmp.toPath(), currentFile.toPath(), StandardCopyOption.REPLACE_EXISTING)
        return current()
    }

    /** Ends the run in progress with [after]; null when none is in progress. The entries are in the store whether or not Spoolman is reachable. */
    fun finish(after: List<LaneWeight>, completed: Boolean = true): List<LedgerEntry>? {
        val run = current() ?: return null
        // A print that was cancelled or failed did not consume its plan: book only what the lanes measured (no plan fallback).
        val entries = LedgerBuilder.build(run.id, if (completed) run.planGPerTool else emptyList(), AfcLaneWeights.usage(run.before, after), run.spoolIdByTool)
        store.record(run.id, run.name, entries)
        currentFile.delete()
        return entries
    }

    /** Drops a run that never printed (cancelled before it started). */
    fun abandon() { currentFile.delete() }
}

/** When a run starts and ends, from what the printer reports. Pure, so it is tested without a printer. */
object RunTracker {
    enum class Action { NONE, BEGIN, FINISH_COMPLETED, FINISH_ABORTED }

    /** [ourFileKey]: the (sanitised) name of the plate this app sent; a job whose file name contains it is ours. */
    fun decide(state: PrinterState, jobFileName: String?, ourFileKey: String?, runInProgress: Boolean): Action {
        return when {
            state.isActiveJob && !runInProgress && ourFileKey != null && jobFileName?.contains(ourFileKey) == true -> Action.BEGIN
            runInProgress && (state == PrinterState.FINISHED || state == PrinterState.READY) -> Action.FINISH_COMPLETED
            runInProgress && (state == PrinterState.CANCELLED || state == PrinterState.ERROR) -> Action.FINISH_ABORTED
            else -> Action.NONE // still printing, or the printer is unreachable / starting / unknown: wait, never guess
        }
    }
}
