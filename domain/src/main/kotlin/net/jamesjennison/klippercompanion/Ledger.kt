package net.jamesjennison.klippercompanion

import kotlin.math.abs
import kotlin.math.max

/**
 * ForgeMatter phase 2, ledger v1: what a print really took from each spool, with where the number came from. One entry per tool per run.
 * Sources are kept side by side ([LedgerEntry.readings]); [LedgerEntry.grams] is the one the entry stands on and [LedgerEntry.basis] says which.
 */
enum class LedgerSource { PLAN, PRINTER_LANE_WEIGHT, PRINTER_TOTAL, SCALE }

/** SCALE = weighed. ESTIMATE = printer-side measurement taken as accurate but not scale-validated. PLAN_ONLY = nothing but the slicer's number. */
enum class Confidence { MEASURED, ESTIMATE, PLAN_ONLY }

data class LedgerReading(val source: LedgerSource, val grams: Double)

data class LedgerEntry(
    val runId: String, val tool: Int, val lane: String?, val spoolId: String?, val grams: Double,
    val basis: LedgerSource, val confidence: Confidence, val readings: List<LedgerReading>, val note: String?,
)

object LedgerBuilder {
    /** A lane reading differing from the plan by more than this much (and [DIVERGE_FRACTION]) is called out in the entry's note. */
    const val DIVERGE_G = 0.3
    const val DIVERGE_FRACTION = 0.15

    /**
     * @param planGPerTool the slicer's per-filament grams (G-code header), index = tool
     * @param usage AFC lane-weight drops from [AfcLaneWeights.usage]; empty when the printer has no lane weights
     * @param scaleGPerTool weighed usage per tool, where the owner weighed before and after
     */
    fun build(
        runId: String, planGPerTool: List<Double>, usage: List<LaneUsage>, spoolIdByTool: Map<Int, String> = emptyMap(),
        scaleGPerTool: Map<Int, Double> = emptyMap(),
    ): List<LedgerEntry> {
        val byTool = usage.filter { it.tool != null }.associateBy { it.tool!! }
        val tools = (planGPerTool.indices.filter { planGPerTool[it] > 0.0 } + byTool.filterValues { it.note == LaneUsageNote.MEASURED }.keys + scaleGPerTool.keys).toSortedSet()
        return tools.map { tool ->
            val plan = planGPerTool.getOrNull(tool)?.takeIf { it > 0.0 }
            val lane = byTool[tool]
            val scale = scaleGPerTool[tool]
            val readings = listOfNotNull(plan?.let { LedgerReading(LedgerSource.PLAN, it) },
                lane?.takeIf { it.note == LaneUsageNote.MEASURED }?.let { LedgerReading(LedgerSource.PRINTER_LANE_WEIGHT, it.usedG) },
                scale?.let { LedgerReading(LedgerSource.SCALE, it) })
            val notes = ArrayList<String>()
            val (basis, grams, confidence) = when {
                scale != null -> Triple(LedgerSource.SCALE, scale, Confidence.MEASURED)
                lane?.note == LaneUsageNote.MEASURED -> Triple(LedgerSource.PRINTER_LANE_WEIGHT, lane.usedG, Confidence.ESTIMATE)
                else -> Triple(LedgerSource.PLAN, plan ?: 0.0, Confidence.PLAN_ONLY)
            }
            if (lane != null && lane.note == LaneUsageNote.WEIGHT_RESET) notes += "The lane's weight was reset during the run (reload or tag applied), so the printer's figure was not used."
            if (lane != null && lane.note == LaneUsageNote.MISSING_AFTER) notes += "The lane was not reported after the run."
            if (lane != null && lane.note == LaneUsageNote.NO_CHANGE && plan != null) notes += "The printer reported no change for a lane the plan used ${"%.2f".format(plan)} g from."
            if (plan != null && basis != LedgerSource.PLAN && abs(grams - plan) > max(DIVERGE_G, plan * DIVERGE_FRACTION))
                notes += "${"%.2f".format(abs(grams - plan))} g ${if (grams > plan) "more" else "less"} than the slicer planned."
            LedgerEntry(runId, tool, lane?.lane, spoolIdByTool[tool], grams, basis, confidence, readings, notes.joinToString(" ").ifBlank { null })
        }
    }
}
