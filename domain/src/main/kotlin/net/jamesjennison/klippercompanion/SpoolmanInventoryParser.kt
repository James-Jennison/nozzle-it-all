package net.jamesjennison.klippercompanion

import org.json.JSONArray
import org.json.JSONObject

/**
 * ForgeMatter phase 2: a Spoolman server's `GET /api/v1/spool` as [InventorySpool]s for [SpoolBinding]. Unlike [Spoolman.parseSpools]
 * (the Moonraker-proxy path, Android), this keeps the spool's tag UID, which Spoolman stores as a custom text field on the spool.
 *
 * The field must be registered once (`POST /field/spool/tag_uid`, type text). Spoolman stores a text field JSON-encoded, so a UID
 * arrives as `"\"047FFE...\""`; it is decoded, upper-cased and stripped of separators to match [U1Tags.cardUids].
 */
object SpoolmanInventoryParser {
    const val TAG_FIELD = "tag_uid"

    /** Archived spools are not candidates. A spool with no remaining weight stays in the list with a null weight. */
    fun parse(response: Any?): List<InventorySpool> {
        val array = response as? JSONArray ?: return emptyList()
        require(array.length() <= 2000) { "Spool list is too large." }
        return (0 until array.length()).mapNotNull { array.optJSONObject(it) }
            .filter { !it.optBoolean("archived") }
            .map { spool ->
                val filament = spool.optJSONObject("filament")
                fun text(o: JSONObject?, f: String) = o?.optString(f)?.takeIf { it.isNotBlank() && it != "null" }
                val remaining = spool.optDouble("remaining_weight").takeIf { it.isFinite() && spool.has("remaining_weight") }
                InventorySpool("spoolman:${spool.optInt("id")}", "spoolman", text(filament?.optJSONObject("vendor"), "name"), text(filament, "material")?.uppercase(),
                    text(filament, "color_hex")?.let { FilamentLanes.normalizeColor(it) }, remaining, tagUidOf(spool))
            }
    }

    internal fun tagUidOf(spool: JSONObject): String? {
        val raw = text(spool.optJSONObject("extra"), TAG_FIELD) ?: return null
        val decoded = try { JSONArray("[$raw]").optString(0) } catch (e: Exception) { raw }
        return decoded.filter { it.isLetterOrDigit() }.uppercase().takeIf { it.isNotEmpty() }
    }

    private fun text(o: JSONObject?, f: String) = o?.optString(f)?.takeIf { it.isNotBlank() && it != "null" }
}
