package net.jamesjennison.klippercompanion

import kotlin.math.abs
import kotlin.math.sqrt

/**
 * ForgeMatter prototype, Stage 2: which owned spool sits in which loaded slot, and whether a colour palette fits what is
 * loaded. Pure rules, no I/O. A paint state N in a 3MF exported with `ExportOptions.SLICER_HANDOFF` selects the slicer's
 * filament N, which is slot (tool) N-1, so [PaletteEntry.tool] is state - 1.
 *
 * The inventory is abstracted as [InventorySpool] so Spoolman (see [Spoolman]), SpoolForge's PhysicalSpool and anything
 * else can feed it without this file depending on any of them.
 */

/** One owned spool from any inventory source. [remainingG] is null when the inventory doesn't know. */
data class InventorySpool(
    val id: String,
    val source: String,
    val vendor: String?,
    val material: String?,
    /** "#RRGGBB" upper case. */
    val colorHex: String?,
    val remainingG: Double?,
    /** Hex UID of the spool's NFC/RFID tag, when the inventory knows it. */
    val tagUid: String? = null,
) {
    val label: String get() = listOfNotNull(vendor, material).joinToString(" ").ifBlank { "Spool $id" }
}

/** Spoolman is the first inventory adapter; archived spools are not candidates. */
fun SpoolmanSpool.toInventorySpool(): InventorySpool =
    InventorySpool("spoolman:$id", "spoolman", vendorName, material, FilamentLanes.normalizeColor(colorHex), remainingWeight)

enum class BindMethod { MANUAL, TAG, MATCH }
enum class BindConfidence { EXACT, CLOSE, WEAK }

/** A slot and the spool judged to be in it. [deltaE] is CIEDE2000 between the slot's reported colour and the spool's. */
data class LaneBinding(val tool: Int, val spool: InventorySpool, val method: BindMethod, val confidence: BindConfidence, val deltaE: Double?,
    /** Why a binding is less sure than its method suggests (a tag whose data no longer matches the spool record); shown to the owner. */
    val note: String? = null)

data class BindingResult(val bindings: List<LaneBinding>, val unbound: List<FilamentSlot>) {
    fun forTool(tool: Int): LaneBinding? = bindings.firstOrNull { it.tool == tool }
}

object ColorDistance {
    /** CIEDE2000 between two "#RRGGBB" colours; null if either isn't one. */
    fun deltaE(a: String?, b: String?): Double? {
        val l1 = lab(parse(a ?: return null) ?: return null); val l2 = lab(parse(b ?: return null) ?: return null)
        return deltaE2000(l1, l2)
    }

    private fun parse(hex: String): DoubleArray? {
        val s = hex.removePrefix("#")
        if (s.length != 6 || !s.all { it.isDigit() || it.lowercaseChar() in 'a'..'f' }) return null
        return doubleArrayOf(s.substring(0, 2).toInt(16).toDouble(), s.substring(2, 4).toInt(16).toDouble(), s.substring(4, 6).toInt(16).toDouble())
    }

    private fun lab(rgb: DoubleArray): DoubleArray {
        fun gamma(v: Double) = if (v > 0.04045) Math.pow((v + 0.055) / 1.055, 2.4) else v / 12.92
        val r = gamma(rgb[0] / 255.0); val g = gamma(rgb[1] / 255.0); val b = gamma(rgb[2] / 255.0)
        val x = (r * 0.4124564 + g * 0.3575761 + b * 0.1804375) * 100.0
        val y = (r * 0.2126729 + g * 0.7151522 + b * 0.0721750) * 100.0
        val z = (r * 0.0193339 + g * 0.1191920 + b * 0.9503041) * 100.0
        fun pivot(v: Double) = if (v > 0.008856) Math.pow(v, 1.0 / 3.0) else 7.787 * v + 16.0 / 116.0
        val fx = pivot(x / 95.047); val fy = pivot(y / 100.000); val fz = pivot(z / 108.883)
        return doubleArrayOf(116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz))
    }

    // Same CIEDE2000 as FlushVolumes' private copy (kept separate so this prototype leaves that file untouched; share later).
    private fun deltaE2000(l1: DoubleArray, l2: DoubleArray): Double {
        val c1 = sqrt(l1[1] * l1[1] + l1[2] * l1[2]); val c2 = sqrt(l2[1] * l2[1] + l2[2] * l2[2])
        val cBar7 = Math.pow((c1 + c2) / 2.0, 7.0)
        val g = 0.5 * (1.0 - sqrt(cBar7 / (cBar7 + Math.pow(25.0, 7.0))))
        val a1p = (1.0 + g) * l1[1]; val a2p = (1.0 + g) * l2[1]
        val c1p = sqrt(a1p * a1p + l1[2] * l1[2]); val c2p = sqrt(a2p * a2p + l2[2] * l2[2])
        fun huePrime(a: Double, b: Double) = (Math.atan2(b, a) * 180.0 / Math.PI).let { if (it < 0.0) it + 360.0 else it }
        val h1p = huePrime(a1p, l1[2]); val h2p = huePrime(a2p, l2[2])
        val dLp = l2[0] - l1[0]; val dCp = c2p - c1p; val hDiff = h2p - h1p
        val dhp = if (c1p * c2p != 0.0) { if (abs(hDiff) <= 180.0) hDiff else if (hDiff > 180.0) hDiff - 360.0 else hDiff + 360.0 } else 0.0
        val dHp = 2.0 * sqrt(c1p * c2p) * Math.sin((dhp * Math.PI) / 360.0)
        val lBarP = (l1[0] + l2[0]) / 2.0; val cBarP = (c1p + c2p) / 2.0
        var hBarP = if (c1p * c2p == 0.0) h1p + h2p else if (abs(hDiff) <= 180.0) (h1p + h2p) / 2.0 else (h1p + h2p + 360.0) / 2.0
        if (hBarP >= 360.0) hBarP -= 360.0
        val t = 1.0 - 0.17 * Math.cos((hBarP - 30.0) * Math.PI / 180.0) + 0.24 * Math.cos((2.0 * hBarP) * Math.PI / 180.0) +
            0.32 * Math.cos((3.0 * hBarP + 6.0) * Math.PI / 180.0) - 0.20 * Math.cos((4.0 * hBarP - 63.0) * Math.PI / 180.0)
        val dTheta = 30.0 * Math.exp(-Math.pow((hBarP - 275.0) / 25.0, 2.0))
        val cBarP7 = Math.pow(cBarP, 7.0)
        val rC = 2.0 * sqrt(cBarP7 / (cBarP7 + Math.pow(25.0, 7.0)))
        val sL = 1.0 + (0.015 * Math.pow(lBarP - 50.0, 2.0)) / sqrt(20.0 + Math.pow(lBarP - 50.0, 2.0))
        val sC = 1.0 + 0.045 * cBarP; val sH = 1.0 + 0.015 * cBarP * t
        val rT = -Math.sin((2.0 * dTheta) * Math.PI / 180.0) * rC
        return sqrt(Math.pow(dLp / sL, 2.0) + Math.pow(dCp / sC, 2.0) + Math.pow(dHp / sH, 2.0) + rT * (dCp / sC) * (dHp / sH))
    }
}

/** The Snapmaker U1 reports each slot's NFC/RFID tag in Moonraker's `filament_detect.info[tool]` (CARD_UID as a byte list). */
object U1Tags {
    /** Upper-case hex UID per tool index; slots with no tag (missing, empty or all zero) are left out. */
    fun cardUids(filamentDetect: org.json.JSONObject?): Map<Int, String> {
        val info = filamentDetect?.optJSONArray("info") ?: return emptyMap()
        val out = LinkedHashMap<Int, String>()
        for (tool in 0 until minOf(info.length(), 16)) {
            val uid = info.optJSONObject(tool)?.optJSONArray("CARD_UID") ?: continue
            val bytes = (0 until minOf(uid.length(), 10)).map { uid.optInt(it, -1) }
            if (bytes.isEmpty() || bytes.any { it !in 0..255 } || bytes.all { it == 0 }) continue
            out[tool] = bytes.joinToString("") { "%02X".format(it) }
        }
        return out
    }
}

object SpoolBinding {
    /** ΔE2000 bands for a loaded slot's colour against a candidate spool's: under 6 is the same product colour, under 18 a near match. */
    const val EXACT_DE = 6.0
    const val CLOSE_DE = 18.0
    const val WEAK_DE = 35.0

    /** Material families that print together with the same slot; "PLA+" and "PLA SILK" bind to PLA only when no better spool exists (penalty). */
    internal fun family(material: String?): String? = material?.uppercase()?.trim()?.takeIf { it.isNotEmpty() }?.let { m ->
        when {
            m.startsWith("PLA") -> "PLA"
            m.startsWith("PETG") -> "PETG"
            m.startsWith("ABS") -> "ABS"
            m.startsWith("ASA") -> "ASA"
            m.startsWith("TPU") -> "TPU"
            else -> m.substringBefore(' ').substringBefore('-')
        }
    }

    /**
     * Binds each loaded slot to at most one spool, and each spool to at most one slot. Order: [manual] (tool -> spool id) first,
     * then NFC tag when the slot and spool share a [tagUid][InventorySpool.tagUid] (reserved: [FilamentSlot] carries no tag UID
     * yet, so [slotTagUids] supplies it), then best colour+material match above [WEAK_DE]. Slots with no acceptable spool are [BindingResult.unbound].
     */
    fun bind(
        slots: List<FilamentSlot>,
        inventory: List<InventorySpool>,
        manual: Map<Int, String> = emptyMap(),
        slotTagUids: Map<Int, String> = emptyMap(),
    ): BindingResult {
        val loaded = slots.filter { it.loaded }
        val used = HashSet<String>()
        val out = ArrayList<LaneBinding>()
        fun conf(de: Double?) = when { de == null -> BindConfidence.WEAK; de <= EXACT_DE -> BindConfidence.EXACT; de <= CLOSE_DE -> BindConfidence.CLOSE; else -> BindConfidence.WEAK }

        for (slot in loaded) {
            val pick = manual[slot.tool]?.let { id -> inventory.firstOrNull { it.id == id } } ?: continue
            if (used.add(pick.id)) out += LaneBinding(slot.tool, pick, BindMethod.MANUAL, conf(ColorDistance.deltaE(slot.colorHex, pick.colorHex)), ColorDistance.deltaE(slot.colorHex, pick.colorHex))
        }
        for (slot in loaded) {
            if (out.any { it.tool == slot.tool }) continue
            val uid = slotTagUids[slot.tool]?.uppercase() ?: continue
            val pick = inventory.firstOrNull { it.tagUid?.uppercase() == uid && it.id !in used } ?: continue
            used += pick.id
            // A tag UID names a tag, not a spool: tags are rewritten and reused. Trust it only while what the slot reports (read from that
            // same tag) still agrees with the spool record; otherwise the binding is kept but marked WEAK, with the reason.
            val de = ColorDistance.deltaE(slot.colorHex, pick.colorHex)
            val fs = family(slot.material); val fp = family(pick.material)
            val why = when {
                fs != null && fp != null && fs != fp -> "The tag matches ${pick.label}, but the slot reports $fs and the spool is $fp. The tag may have been rewritten for another spool."
                de != null && de > CLOSE_DE -> "The tag matches ${pick.label}, but the slot's colour differs from that spool's (ΔE %.0f). The tag may have been rewritten for another spool.".format(de)
                else -> null
            }
            out += LaneBinding(slot.tool, pick, BindMethod.TAG, if (why == null) BindConfidence.EXACT else BindConfidence.WEAK, de, why)
        }
        // Greedy over all (slot, spool) candidate pairs, best score first, so one slot can't steal another's only good spool.
        data class Cand(val slot: FilamentSlot, val spool: InventorySpool, val score: Double, val de: Double?)
        val cands = ArrayList<Cand>()
        for (slot in loaded) {
            if (out.any { it.tool == slot.tool }) continue
            for (sp in inventory) {
                if (sp.id in used || (sp.remainingG != null && sp.remainingG <= 0.0)) continue
                val fs = family(slot.material); val fp = family(sp.material)
                if (fs != null && fp != null && fs != fp) continue // never bind across material families
                val de = ColorDistance.deltaE(slot.colorHex, sp.colorHex) ?: continue
                if (de > WEAK_DE) continue
                var score = de
                if (slot.material != null && sp.material != null && !slot.material.equals(sp.material, true)) score += 4.0 // PLA vs PLA+ etc.
                if (slot.vendor != null && sp.vendor != null && !slot.vendor.equals(sp.vendor, true)) score += 2.0
                cands += Cand(slot, sp, score, de)
            }
        }
        for (c in cands.sortedBy { it.score }) {
            if (out.any { it.tool == c.slot.tool } || c.spool.id in used) continue
            used += c.spool.id
            out += LaneBinding(c.slot.tool, c.spool, BindMethod.MATCH, conf(c.de), c.de)
        }
        return BindingResult(out.sortedBy { it.tool }, loaded.filter { s -> out.none { it.tool == s.tool } })
    }
}

/** One colour the design uses. [tool] is the 0-based slot it prints with; [material] and [estimatedG] are optional. */
data class PaletteEntry(val tool: Int, val colorHex: String?, val material: String? = null, val estimatedG: Double? = null)

enum class Severity { BLOCK, WARN, INFO }
enum class IssueCode { NO_SLOT, SLOT_EMPTY, MATERIAL_MISMATCH, COLOR_DIFFERS, NO_SPOOL_BOUND, SPOOL_TOO_LOW, SPOOL_AMOUNT_UNKNOWN, WEAK_BINDING }
data class PaletteIssue(val severity: Severity, val tool: Int, val code: IssueCode, val message: String)

object PaletteValidation {
    /** Loaded colour vs the design's, ΔE2000. Above 25 the printed colour will read as a different colour; above 12 it is visibly shifted. */
    const val COLOR_WARN_DE = 12.0
    const val COLOR_BLOCK_DE = 25.0
    /** Grams kept in reserve when judging whether a spool is enough (spool tail, tangle, purge variance). */
    const val RESERVE_G = 10.0

    fun validate(palette: List<PaletteEntry>, slots: List<FilamentSlot>, binding: BindingResult): List<PaletteIssue> {
        val issues = ArrayList<PaletteIssue>()
        for (e in palette.sortedBy { it.tool }) {
            val n = e.tool + 1
            val slot = slots.firstOrNull { it.tool == e.tool }
            if (slot == null) { issues += PaletteIssue(Severity.BLOCK, e.tool, IssueCode.NO_SLOT, "The design uses colour $n but the printer has no slot $n."); continue }
            if (!slot.loaded) { issues += PaletteIssue(Severity.BLOCK, e.tool, IssueCode.SLOT_EMPTY, "Slot $n has no filament loaded."); continue }
            val fm = SpoolBinding.family(e.material); val fl = SpoolBinding.family(slot.material)
            if (fm != null && fl != null && fm != fl) issues += PaletteIssue(Severity.BLOCK, e.tool, IssueCode.MATERIAL_MISMATCH, "Colour $n wants $fm but slot $n holds $fl.")
            val de = ColorDistance.deltaE(e.colorHex, slot.colorHex)
            if (de != null && de > COLOR_BLOCK_DE) issues += PaletteIssue(Severity.WARN, e.tool, IssueCode.COLOR_DIFFERS, "Slot $n's colour is very different from the design's colour $n (ΔE %.0f).".format(de))
            else if (de != null && de > COLOR_WARN_DE) issues += PaletteIssue(Severity.INFO, e.tool, IssueCode.COLOR_DIFFERS, "Slot $n's colour is visibly shifted from the design's colour $n (ΔE %.0f).".format(de))
            val b = binding.forTool(e.tool)
            if (b == null) { issues += PaletteIssue(Severity.INFO, e.tool, IssueCode.NO_SPOOL_BOUND, "Slot $n isn't matched to a spool in your inventory, so its remaining filament can't be checked."); continue }
            if (b.confidence == BindConfidence.WEAK && b.method == BindMethod.MATCH) issues += PaletteIssue(Severity.INFO, e.tool, IssueCode.WEAK_BINDING, "Slot $n looks like ${b.spool.label}, but only loosely; confirm it.")
            if (b.method == BindMethod.TAG && b.note != null) issues += PaletteIssue(Severity.WARN, e.tool, IssueCode.WEAK_BINDING, "Slot $n: ${b.note} Confirm which spool it is before trusting its remaining weight.")
            val need = e.estimatedG
            val have = b.spool.remainingG
            if (need != null && have == null) issues += PaletteIssue(Severity.INFO, e.tool, IssueCode.SPOOL_AMOUNT_UNKNOWN, "${b.spool.label} has no remaining weight recorded; can't tell if it is enough.")
            else if (need != null && have != null && have < need + RESERVE_G) issues += PaletteIssue(Severity.BLOCK, e.tool, IssueCode.SPOOL_TOO_LOW,
                "${b.spool.label} has about %.0f g left; this print needs about %.0f g (plus %.0f g reserve).".format(have, need, RESERVE_G))
        }
        return issues
    }

    fun canPrint(issues: List<PaletteIssue>) = issues.none { it.severity == Severity.BLOCK }
}
