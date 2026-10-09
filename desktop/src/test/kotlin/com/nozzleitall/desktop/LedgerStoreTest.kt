package com.nozzleitall.desktop

import com.nozzleitall.desktop.loop.*
import com.sun.net.httpserver.HttpServer
import net.jamesjennison.klippercompanion.*
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.net.InetSocketAddress

class LedgerStoreTest {
    @get:Rule val tmp = TemporaryFolder()

    /** A tiny Spoolman: GET /spool/{id} and PUT /spool/{id}/use on in-memory weights. [dropReply] applies the use but answers 500 (a lost answer). */
    private class FakeSpoolman(val weights: MutableMap<Int, Double>, var dropReply: Boolean = false, var down: Boolean = false) {
        var useCalls = 0
        private val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0).apply {
            createContext("/api/v1/spool/") { ex ->
                fun reply(code: Int, body: String) { val b = body.toByteArray(); ex.sendResponseHeaders(code, b.size.toLong()); ex.responseBody.use { it.write(b) } }
                if (down) return@createContext reply(503, "down")
                val parts = ex.requestURI.path.removePrefix("/api/v1/spool/").split("/"); val id = parts[0].toInt()
                if (id !in weights) return@createContext reply(404, "{}")
                if (ex.requestMethod == "PUT" && parts.getOrNull(1) == "use") {
                    useCalls++; weights[id] = weights[id]!! - JSONObject(ex.requestBody.readBytes().decodeToString()).getDouble("use_weight")
                    if (dropReply) reply(500, "x") else reply(200, """{"id":$id,"remaining_weight":${weights[id]}}""")
                } else reply(200, """{"id":$id,"remaining_weight":${weights[id]}}""")
            }
            start()
        }
        val addr get() = "127.0.0.1:${server.address.port}"
        fun stop() = server.stop(0)
    }

    private fun entry(run: String, tool: Int, spool: String?, g: Double) =
        LedgerEntry(run, tool, "CANVAS_${tool + 1}", spool, g, LedgerSource.PRINTER_LANE_WEIGHT, Confidence.ESTIMATE, listOf(LedgerReading(LedgerSource.PLAN, g)), null)

    private fun store() = LedgerStore(java.io.File(tmp.root, "ledger.json"))

    @Test fun eachEntryIsSentOnceAndASecondFlushSendsNothing() {
        val sm = FakeSpoolman(mutableMapOf(9 to 900.0, 10 to 800.0)); val st = store()
        st.record("r1", "piece", listOf(entry("r1", 0, "spoolman:9", 22.45), entry("r1", 1, "spoolman:10", 19.4), entry("r1", 2, null, 5.0)))
        val http = SpoolmanHttp(sm.addr)
        assertEquals(2, LedgerWriter.flush(st, http).written); assertEquals(2, sm.useCalls)
        assertEquals(0, LedgerWriter.flush(st, http).written); assertEquals(2, sm.useCalls)
        assertEquals(877.55, sm.weights[9]!!, 1e-9)
        assertEquals(listOf(WriteState.WRITTEN, WriteState.WRITTEN, WriteState.SKIPPED), st.entriesOf("r1").map { it.state })
        sm.stop()
    }

    @Test fun recordingTheSameRunAgainChangesNothing() {
        val st = store(); assertTrue(st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 1.0))))
        assertFalse(st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 99.0))))
        assertEquals(1.0, st.entriesOf("r1")[0].entry.grams, 0.0)
    }

    @Test fun aLostReplyThatDidLandIsRecognisedAndNotSentTwice() {
        val sm = FakeSpoolman(mutableMapOf(9 to 900.0), dropReply = true); val st = store()
        st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 10.0)))
        val rep = LedgerWriter.flush(st, SpoolmanHttp(sm.addr))
        assertEquals(1, rep.written); assertEquals(1, sm.useCalls); assertEquals(890.0, sm.weights[9]!!, 1e-9)
        assertEquals(WriteState.WRITTEN, st.entriesOf("r1")[0].state)
        LedgerWriter.flush(st, SpoolmanHttp(sm.addr)); assertEquals(1, sm.useCalls)
        sm.stop()
    }

    @Test fun anUnreachableSpoolmanLeavesEntriesPendingAndNothingIsLost() {
        val sm = FakeSpoolman(mutableMapOf(9 to 900.0), down = true); val st = store()
        st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 10.0)))
        val rep = LedgerWriter.flush(st, SpoolmanHttp(sm.addr))
        assertEquals(0, rep.written); assertEquals(1, rep.retryable); assertEquals(0, sm.useCalls)
        sm.down = false; assertEquals(1, LedgerWriter.flush(st, SpoolmanHttp(sm.addr)).written); assertEquals(1, sm.useCalls)
        sm.stop()
    }

    @Test fun aSpoolChangedBehindOurBackIsFlaggedNotGuessed() {
        val sm = FakeSpoolman(mutableMapOf(9 to 900.0), dropReply = true); val st = store()
        st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 10.0)))
        st.update("r1", 0) { it.copy(state = WriteState.ATTEMPTED, remainingBefore = 900.0) }
        sm.weights[9] = 850.0 // someone re-weighed the spool in Spoolman
        val rep = LedgerWriter.flush(st, SpoolmanHttp(sm.addr))
        assertEquals(1, rep.needsReview); assertEquals(0, sm.useCalls)
        assertTrue(st.entriesOf("r1")[0].review!!.contains("850.00"))
        sm.stop()
    }

    @Test fun theStoreSurvivesARestart() {
        val st = store(); st.record("r1", "p", listOf(entry("r1", 0, "spoolman:9", 10.0)))
        st.update("r1", 0) { it.copy(state = WriteState.WRITTEN, remainingAfter = 890.0) }
        val again = store().entriesOf("r1")[0]
        assertEquals(WriteState.WRITTEN, again.state); assertEquals(890.0, again.remainingAfter!!, 0.0)
        assertEquals(listOf(LedgerSource.PLAN), again.entry.readings.map { it.source }); assertEquals("spoolman:9", again.entry.spoolId)
    }
}
