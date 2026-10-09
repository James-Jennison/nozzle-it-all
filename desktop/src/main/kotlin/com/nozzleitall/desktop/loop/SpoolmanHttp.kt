package com.nozzleitall.desktop.loop

import net.jamesjennison.klippercompanion.InventorySpool
import net.jamesjennison.klippercompanion.SpoolmanInventoryParser
import org.json.JSONArray
import java.net.URI
import java.net.http.HttpClient
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.time.Duration

/**
 * Reads a Spoolman server directly (not through Moonraker's proxy). Spoolman has no authentication by design, so the address
 * should be on a private network (the owner's is a Tailscale address). Read-only; usage write-back is the ledger's job.
 */
class SpoolmanHttp(baseUrl: String, private val client: HttpClient = HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(5)).build()) {
    private val base = baseUrl.trim().trimEnd('/').let { if (it.startsWith("http://") || it.startsWith("https://")) it else "http://$it" }

    sealed interface Result {
        data class Ok(val spools: List<InventorySpool>, val version: String?) : Result
        data class Unavailable(val reason: String) : Result
    }

    fun read(): Result = try {
        val version = get("/api/v1/info").let { org.json.JSONObject(it).optString("version").ifBlank { null } }
        Result.Ok(SpoolmanInventoryParser.parse(JSONArray(get("/api/v1/spool"))), version)
    } catch (e: Exception) {
        Result.Unavailable(e.message ?: e::class.simpleName ?: "unreachable")
    }

    /** The spool's remaining weight in grams, or null when Spoolman can't say (unreachable, unknown spool). */
    fun remainingOf(spoolmanId: String): Double? = try {
        org.json.JSONObject(get("/api/v1/spool/${spoolmanId.removePrefix("spoolman:").toInt()}")).optDouble("remaining_weight").takeIf { it.isFinite() }
    } catch (e: Exception) { null }

    /** Records [grams] used from spool [spoolmanId] (the number in "spoolman:5" or just "5"). The caller keeps track of what it already sent: this adds every time. */
    fun recordUse(spoolmanId: String, grams: Double): UseResult = try {
        val id = spoolmanId.removePrefix("spoolman:").toInt()
        require(grams.isFinite() && grams > 0.0) { "Nothing to record." }
        val body = org.json.JSONObject().put("use_weight", grams).toString()
        val response = client.send(HttpRequest.newBuilder(URI.create("$base/api/v1/spool/$id/use")).timeout(Duration.ofSeconds(10))
            .header("Content-Type", "application/json").PUT(HttpRequest.BodyPublishers.ofString(body)).build(), HttpResponse.BodyHandlers.ofString())
        if (response.statusCode() == 200) UseResult.Recorded(org.json.JSONObject(response.body()).optDouble("remaining_weight").takeIf { it.isFinite() })
        else UseResult.Failed("Spoolman answered HTTP ${response.statusCode()}")
    } catch (e: Exception) { UseResult.Failed(e.message ?: e::class.simpleName ?: "failed") }

    sealed interface UseResult {
        data class Recorded(val remainingG: Double?) : UseResult
        data class Failed(val reason: String) : UseResult
    }

    private fun get(path: String): String {
        val response = client.send(HttpRequest.newBuilder(URI.create(base + path)).timeout(Duration.ofSeconds(10)).GET().build(), HttpResponse.BodyHandlers.ofString())
        check(response.statusCode() == 200) { "Spoolman answered HTTP ${response.statusCode()} for $path" }
        return response.body()
    }
}
