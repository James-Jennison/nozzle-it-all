package com.nozzleitall.desktop

import com.nozzleitall.desktop.loop.SpoolmanHttp
import com.sun.net.httpserver.HttpServer
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.net.InetSocketAddress

class SpoolmanHttpTest {
    private fun serve(vararg routes: Pair<String, Pair<Int, String>>, block: (String) -> Unit) {
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        routes.forEach { (path, r) -> server.createContext(path) { ex -> val b = r.second.toByteArray(); ex.sendResponseHeaders(r.first, b.size.toLong()); ex.responseBody.use { it.write(b) } } }
        server.start()
        try { block("127.0.0.1:${server.address.port}") } finally { server.stop(0) }
    }

    @Test fun readsInfoAndSpools() = serve(
        "/api/v1/info" to (200 to """{"version":"0.27.0"}"""),
        "/api/v1/spool" to (200 to """[{"id":3,"archived":false,"remaining_weight":812.5,"filament":{"material":"PLA","color_hex":"212121","vendor":{"name":"Elegoo"}}}]"""),
    ) { addr ->
        val r = SpoolmanHttp(addr).read() as SpoolmanHttp.Result.Ok
        assertEquals("0.27.0", r.version)
        assertEquals(listOf("spoolman:3"), r.spools.map { it.id }); assertEquals(812.5, r.spools[0].remainingG!!, 0.0)
    }

    @Test fun anErrorStatusIsUnavailableNotACrash() = serve("/api/v1/info" to (500 to "boom")) { addr ->
        assertTrue(SpoolmanHttp(addr).read() is SpoolmanHttp.Result.Unavailable)
    }

    @Test fun nothingListeningIsUnavailable() {
        assertTrue(SpoolmanHttp("127.0.0.1:1").read() is SpoolmanHttp.Result.Unavailable)
    }

    /** Env-gated: SPOOLMAN_URL=http://100.110.182.93:7912 reads the owner's real server. */
    @Test fun liveServer() {
        val url = System.getenv("SPOOLMAN_URL"); assumeTrue(url != null)
        val r = SpoolmanHttp(url).read() as SpoolmanHttp.Result.Ok
        println("LIVE Spoolman ${r.version}: ${r.spools.size} spools, tags=${r.spools.mapNotNull { it.tagUid }}")
        assertTrue(r.spools.isNotEmpty())
    }
}

class SpoolmanRecordUseTest {
    private fun serve(handler: (String, String, String) -> Pair<Int, String>, block: (String) -> Unit) {
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { ex -> val (code, out) = handler(ex.requestMethod, ex.requestURI.path, ex.requestBody.readBytes().decodeToString())
            val b = out.toByteArray(); ex.sendResponseHeaders(code, b.size.toLong()); ex.responseBody.use { it.write(b) } }
        server.start(); try { block("127.0.0.1:${server.address.port}") } finally { server.stop(0) }
    }

    @Test fun putsUseWeightToTheSpool() {
        var seen = Triple("", "", "")
        serve({ m, p, b -> seen = Triple(m, p, b); 200 to """{"id":5,"remaining_weight":997.58}""" }) { addr ->
            val r = SpoolmanHttp(addr).recordUse("spoolman:5", 2.419) as SpoolmanHttp.UseResult.Recorded
            assertEquals(997.58, r.remainingG!!, 1e-9)
        }
        assertEquals("PUT", seen.first); assertEquals("/api/v1/spool/5/use", seen.second); assertEquals(2.419, org.json.JSONObject(seen.third).getDouble("use_weight"), 1e-9)
    }

    @Test fun failuresAreReportedNotThrown() {
        serve({ _, _, _ -> 404 to "no" }) { addr -> assertTrue(SpoolmanHttp(addr).recordUse("spoolman:99", 1.0) is SpoolmanHttp.UseResult.Failed) }
        assertTrue(SpoolmanHttp("127.0.0.1:1").recordUse("5", 1.0) is SpoolmanHttp.UseResult.Failed)
        assertTrue(SpoolmanHttp("127.0.0.1:1").recordUse("5", -1.0) is SpoolmanHttp.UseResult.Failed)
        assertTrue(SpoolmanHttp("127.0.0.1:1").recordUse("notanid", 1.0) is SpoolmanHttp.UseResult.Failed)
    }
}
