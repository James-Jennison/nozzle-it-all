package com.nozzleitall.desktop

import com.nozzleitall.desktop.loop.*
import com.nozzleitall.printer.ConnectionRoute
import com.nozzleitall.printer.PrinterState
import com.nozzleitall.printer.PrinterStatus
import net.jamesjennison.klippercompanion.*
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class RunRecorderTest {
    @get:Rule val tmp = TemporaryFolder()
    private fun store() = LedgerStore(java.io.File(tmp.root, "ledger.json"))
    private fun recorder(s: LedgerStore = store()) = RunRecorder(s, java.io.File(tmp.root, "run-current.json"))
    private fun lanes(vararg w: Double) = w.mapIndexed { i, x -> LaneWeight("CANVAS_${i + 1}", i, x, 1000.0, 100.0 * i, null, null) }
    private val plan = listOf(22.01, 19.56, 19.78, 22.51)
    private val spools = mapOf(0 to "spoolman:9", 1 to "spoolman:10", 2 to "spoolman:11", 3 to "spoolman:12")

    @Test fun beginThenFinishRecordsTheLaneDrops() {
        val st = store(); val r = recorder(st)
        assertNotNull(r.begin("run-3", "bands", plan, spools, lanes(1000.0, 1000.0, 1000.0, 1000.0)))
        val e = r.finish(lanes(977.55, 980.599, 980.389, 977.681))!!
        assertEquals(listOf(22.45, 19.401, 19.611, 22.319), e.map { Math.round(it.grams * 1000) / 1000.0 })
        assertEquals(listOf("spoolman:9", "spoolman:10", "spoolman:11", "spoolman:12"), e.map { it.spoolId })
        assertEquals(4, st.entriesOf("run-3").size); assertNull(r.current())
        assertTrue(st.entriesOf("run-3").all { it.state == WriteState.PENDING })
    }

    @Test fun aRestartInTheMiddleOfAPrintKeepsTheStartingReading() {
        recorder().begin("run-4", "bands", plan, spools, lanes(1000.0, 990.0, 1000.0, 1000.0))
        val again = recorder() // a new instance, as after restarting the app
        val cur = again.current()!!
        assertEquals("run-4", cur.id); assertEquals(990.0, cur.before[1].weightG, 0.0); assertEquals(plan, cur.planGPerTool); assertEquals(spools, cur.spoolIdByTool)
        assertEquals(10.0, again.finish(lanes(1000.0, 980.0, 1000.0, 1000.0))!![1].grams, 1e-9)
    }

    @Test fun finishingTwiceOrWithoutARunDoesNothing() {
        val r = recorder(); assertNull(r.finish(lanes(1.0)))
        r.begin("run-5", "x", plan, spools, lanes(1000.0, 1000.0, 1000.0, 1000.0)); assertNotNull(r.finish(lanes(990.0, 990.0, 990.0, 990.0))); assertNull(r.finish(lanes(1.0)))
    }

    @Test fun aSecondBeginKeepsTheRunAlreadyInProgress() {
        val r = recorder(); r.begin("a", "x", plan, spools, lanes(1000.0))
        assertEquals("a", r.begin("b", "y", plan, spools, lanes(500.0))!!.id)
    }

    @Test fun aPrinterWithoutLaneWeightsStartsNoRun() {
        assertNull(recorder().begin("a", "x", plan, spools, emptyList()))
    }

    @Test fun theStatusExtensionIsReadBack() {
        val ext = listOf(mapOf("lane" to "CANVAS_1", "tool" to 0, "weightG" to 807.5, "initialG" to 1000.0, "odometerMm" to 53.7), mapOf("lane" to "bad"))
        val w = LaneWeightsExt.fromStatus(PrinterStatus(PrinterState.READY, ConnectionRoute.LAN, extensions = mapOf(LaneWeightsExt.KEY to ext)))
        assertEquals(1, w.size); assertEquals(807.5, w[0].weightG, 0.0); assertEquals(0, w[0].tool); assertEquals(53.7, w[0].odometerMm!!, 0.0)
        assertTrue(LaneWeightsExt.fromStatus(null).isEmpty())
    }
}
