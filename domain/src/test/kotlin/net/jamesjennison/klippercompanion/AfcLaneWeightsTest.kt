package net.jamesjennison.klippercompanion

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

/** Fixture: the owner's COSMOS (Elegoo Centauri Carbon + CANVAS), read-only `printer/objects/query`, 2026-10-08. */
class AfcLaneWeightsTest {
    private val lanes = AfcLaneWeights.parse(JSONObject(javaClass.getResource("/cosmos_canvas_objects.json")!!.readText()))

    @Test fun readsTheFourCanvasLanes() {
        assertEquals(listOf("CANVAS_1", "CANVAS_2", "CANVAS_3", "CANVAS_4"), lanes.map { it.lane })
        assertEquals(listOf(0, 1, 2, 3), lanes.map { it.tool })
        assertEquals(807.4958, lanes[0].weightG, 0.001); assertEquals(646.7375, lanes[1].weightG, 0.001)
        assertEquals(listOf("#F5BEC5", "#FFFFFF", "#212121", "#9E9E9E"), lanes.map { it.colorHex })
        assertTrue(lanes.all { it.initialG == 1000.0 && it.material == "PLA" && it.odometerMm != null })
    }

    @Test fun usageIsTheDropInWeight() {
        val after = lanes.map { if (it.lane == "CANVAS_2") it.copy(weightG = it.weightG - 3.2) else if (it.lane == "CANVAS_4") it.copy(weightG = it.weightG - 0.02) else it }
        val u = AfcLaneWeights.usage(lanes, after).associateBy { it.lane }
        assertEquals(3.2, u["CANVAS_2"]!!.usedG, 1e-6); assertEquals(LaneUsageNote.MEASURED, u["CANVAS_2"]!!.note)
        assertEquals(LaneUsageNote.NO_CHANGE, u["CANVAS_4"]!!.note) // below the noise floor
        assertEquals(LaneUsageNote.NO_CHANGE, u["CANVAS_1"]!!.note)
    }

    @Test fun aWeightThatRoseIsAReloadNotNegativeUsage() {
        val after = lanes.map { if (it.lane == "CANVAS_1") it.copy(weightG = 1000.0) else it }
        val u = AfcLaneWeights.usage(lanes, after).first { it.lane == "CANVAS_1" }
        assertEquals(LaneUsageNote.WEIGHT_RESET, u.note); assertEquals(0.0, u.usedG, 0.0)
    }

    @Test fun aLaneMissingAfterIsReportedNotDropped() {
        val u = AfcLaneWeights.usage(lanes, lanes.drop(1))
        assertEquals(LaneUsageNote.MISSING_AFTER, u.first { it.lane == "CANVAS_1" }.note)
    }

    @Test fun otherAfcUnitsAndGarbageParse() {
        val o = JSONObject("""{"status": {"AFC_lane lane1": {"name": "lane1", "map": "T0", "weight": 500.0, "color": "#ff0000"}, "AFC_lane bad": {"weight": null}, "gcode_macro X": {"weight": 1}}}""")
        val l = AfcLaneWeights.parse(o)
        assertEquals(1, l.size); assertEquals("#FF0000", l[0].colorHex); assertEquals(0, l[0].tool)
    }
}
