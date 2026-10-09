package net.jamesjennison.klippercompanion

import org.junit.Assert.*
import org.junit.Test

/** The numbers are the owner's first before/after run on the COSMOS, 2026-10-08 (PHASE2-LOG.md). */
class LedgerTest {
    private val plan = listOf(1.91, 1.88, 1.75, 1.72)
    private val usage = listOf(2.419, 1.856, 1.728, 1.673).mapIndexed { i, g -> LaneUsage("CANVAS_${i + 1}", i, g, LaneUsageNote.MEASURED) }

    @Test fun laneWeightIsTheBasisAndDivergenceIsNoted() {
        val e = LedgerBuilder.build("run1", plan, usage, mapOf(0 to "spoolman:5"))
        assertEquals(4, e.size)
        assertTrue(e.all { it.basis == LedgerSource.PRINTER_LANE_WEIGHT && it.confidence == Confidence.ESTIMATE })
        assertEquals(2.419, e[0].grams, 1e-9); assertEquals("spoolman:5", e[0].spoolId); assertEquals("CANVAS_1", e[0].lane)
        assertEquals(listOf(LedgerSource.PLAN, LedgerSource.PRINTER_LANE_WEIGHT), e[0].readings.map { it.source })
        assertTrue(e[0].note!!, e[0].note!!.contains("0.51 g more than the slicer planned"))
        assertNull(e[1].note); assertNull(e[2].note); assertNull(e[3].note) // within 0.3 g / 15 %
    }

    @Test fun aScaleReadingOutranksThePrinter() {
        val e = LedgerBuilder.build("run2", plan, usage, scaleGPerTool = mapOf(1 to 1.9))
        assertEquals(LedgerSource.SCALE, e[1].basis); assertEquals(Confidence.MEASURED, e[1].confidence); assertEquals(1.9, e[1].grams, 0.0)
        assertEquals(3, e[1].readings.size)
    }

    @Test fun noLaneWeightsFallsBackToThePlanAndSaysSo() {
        val e = LedgerBuilder.build("run3", plan, emptyList())
        assertTrue(e.all { it.basis == LedgerSource.PLAN && it.confidence == Confidence.PLAN_ONLY })
        assertEquals(plan, e.map { it.grams })
    }

    @Test fun aResetLaneIsNotTrusted() {
        val u = usage.map { if (it.tool == 2) it.copy(usedG = 0.0, note = LaneUsageNote.WEIGHT_RESET) else it }
        val e = LedgerBuilder.build("run4", plan, u)[2]
        assertEquals(LedgerSource.PLAN, e.basis); assertEquals(1.75, e.grams, 0.0); assertTrue(e.note!!.contains("reset"))
    }

    @Test fun toolsThePlanDidNotUseAreLeftOut() {
        val e = LedgerBuilder.build("run5", listOf(2.0, 0.0, 0.0, 0.0), usage.map { it.copy(usedG = 0.0, note = LaneUsageNote.NO_CHANGE) })
        assertEquals(listOf(0), e.map { it.tool }); assertTrue(e[0].note!!.contains("no change"))
    }
}
