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
