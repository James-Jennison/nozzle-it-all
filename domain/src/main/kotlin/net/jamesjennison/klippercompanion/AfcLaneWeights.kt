package net.jamesjennison.klippercompanion

import org.json.JSONObject

/**
 * ForgeMatter phase 2 (ledger v1): the printer-side, per-lane remaining weight that AFC keeps (`AFC_canvas_lane <lane>.weight` on the
 * COSMOS's CANVAS; `AFC_lane <lane>` on other AFC units). Upstream AFC derives it from forward extruder movement (density x diameter,
 * 10 s timer), so it is a printer-side *position* measurement and, unlike the G-code plan, likely includes Klipper-side purges. It is
 * not a scale reading and the CANVAS fork's code has not been seen, hence [LedgerSource] confidence stays "estimate" until validated.
 */
data class LaneWeight(val lane: String, val tool: Int?, val weightG: Double, val initialG: Double?, val odometerMm: Double?, val material: String?, val colorHex: String?)

data class LaneUsage(val lane: String, val tool: Int?, val usedG: Double, val note: LaneUsageNote)

enum class LaneUsageNote { MEASURED, NO_CHANGE, WEIGHT_RESET, MISSING_AFTER }

object AfcLaneWeights {
    private val prefixes = listOf("AFC_canvas_lane ", "AFC_lane ")

    /** Reads `result.status` (or the status object itself) of a `printer/objects/query`; lanes without a finite weight are skipped. */
    fun parse(response: JSONObject): List<LaneWeight> {
        val status = response.optJSONObject("result")?.optJSONObject("status") ?: response.optJSONObject("status") ?: response
        val out = LinkedHashMap<String, LaneWeight>()
        for (key in status.keys()) {
            val prefix = prefixes.firstOrNull { key.startsWith(it) } ?: continue
            val o = status.optJSONObject(key) ?: continue
            val w = o.optDouble("weight").takeIf { it.isFinite() && o.has("weight") && !o.isNull("weight") } ?: continue
            val lane = o.optString("name").ifBlank { key.removePrefix(prefix) }
            // CANVAS names a lane's tool "T0".."T3" in `map`; AFC_lane has the same field.
            val tool = Regex("""^T(\d+)$""").find(o.optString("map"))?.groupValues?.get(1)?.toIntOrNull()
            fun num(f: String) = o.optDouble(f).takeIf { it.isFinite() && o.has(f) && !o.isNull(f) }
            out.putIfAbsent(lane, LaneWeight(lane, tool, w, num("initial_weight"), num("odometer_distance"),
                o.optString("material").takeIf { it.isNotBlank() }, o.optString("color").takeIf { it.isNotBlank() }?.uppercase()))
        }
        return out.values.sortedBy { it.tool ?: Int.MAX_VALUE }
    }

    /**
     * Grams each lane used between two readings. A weight that went *up* means the lane was reloaded or its weight was set (a tag was
     * applied, `SET_WEIGHT`): no usage is claimed for it, and the entry says why. Usage under [noiseG] reads as no change.
     */
    fun usage(before: List<LaneWeight>, after: List<LaneWeight>, noiseG: Double = 0.05): List<LaneUsage> {
        val now = after.associateBy { it.lane }
        return before.map { b ->
            val a = now[b.lane] ?: return@map LaneUsage(b.lane, b.tool, 0.0, LaneUsageNote.MISSING_AFTER)
            val d = b.weightG - a.weightG
            when {
                d < -noiseG -> LaneUsage(b.lane, b.tool, 0.0, LaneUsageNote.WEIGHT_RESET)
                d <= noiseG -> LaneUsage(b.lane, b.tool, 0.0, LaneUsageNote.NO_CHANGE)
                else -> LaneUsage(b.lane, b.tool, d, LaneUsageNote.MEASURED)
            }
        }
    }
}
