package net.jamesjennison.klippercompanion

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

/** The fixture is the real `GET /api/v1/spool?allow_archived=true` of the owner's Spoolman v0.27.0 (nothing-bud-m3-staging), 2026-10-08, seeded with the COSMOS lanes and the U1's tagged spools (test data). */
class SpoolmanInventoryParserTest {
    private val live = JSONArray(javaClass.getResource("/spoolman_spool_list.json")!!.readText())
    private val spools = SpoolmanInventoryParser.parse(live)

    @Test fun parsesAllEightSpools() {
        assertEquals(8, spools.size)
        assertTrue(spools.all { it.source == "spoolman" && it.remainingG == 1000.0 })
        assertEquals("spoolman:1", spools[0].id)
        assertEquals(listOf("#F5BEC5", "#FFFFFF", "#212121", "#929292"), spools.take(4).map { it.colorHex })
        assertEquals("Elegoo PLA", spools[0].label)
    }

    @Test fun tagUidsComeFromTheExtraField() {
        assertEquals(listOf(null, null, null, null), spools.take(4).map { it.tagUid })
        assertEquals(listOf("047FFEA68D2681", "B0DBF969", "0493FEA68D2681", "046EFEA68D2681"), spools.drop(4).map { it.tagUid })
    }

    @Test fun tagsFromSpoolmanBindTheSameWayAsTheU1ReportsThem() {
        // The U1's captured filament_detect UIDs (U1CapturedTest) against these spools: tag binding, not colour.
        val slots = listOf(0 to "047FFEA68D2681", 1 to "B0DBF969", 2 to "0493FEA68D2681", 3 to "046EFEA68D2681").map { (t, _) ->
            FilamentSlot(tool = t, material = "PLA", colorHex = null, vendor = null)
        }
        val tags = mapOf(0 to "047FFEA68D2681", 1 to "B0DBF969", 2 to "0493FEA68D2681", 3 to "046EFEA68D2681")
        val r = SpoolBinding.bind(slots, spools, emptyMap(), tags)
        assertEquals(listOf("spoolman:5", "spoolman:6", "spoolman:7", "spoolman:8"), r.bindings.sortedBy { it.tool }.map { it.spool.id })
        assertTrue(r.bindings.all { it.method == BindMethod.TAG })
    }

    @Test fun archivedSpoolsAreSkippedAndBadInputIsEmpty() {
        val a = JSONArray("""[{"id": 1, "archived": true, "filament": {"material": "pla"}}, {"id": 2, "archived": false, "filament": {"material": "pla", "color_hex": "ff0000"}, "extra": {"tag_uid": "\"04:AA\""}}]""")
        val r = SpoolmanInventoryParser.parse(a)
        assertEquals(listOf("spoolman:2"), r.map { it.id })
        assertEquals("PLA", r[0].material); assertEquals("#FF0000", r[0].colorHex); assertEquals("04AA", r[0].tagUid); assertNull(r[0].remainingG)
        assertTrue(SpoolmanInventoryParser.parse(JSONObject("{}")).isEmpty())
        assertTrue(SpoolmanInventoryParser.parse(null).isEmpty())
    }
}
