package net.jamesjennison.klippercompanion

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

/** Real Moonraker output captured read-only from the owner's Snapmaker U1 (PAXX tags), 2026-10-08, printer idle. Trimmed to the fields the code reads. */
class U1CapturedTest {
    private val taskConfig = JSONObject("""{"filament_vendor": ["polymaker", "Snapmaker", "ELEGOO", "Gryddle"], "filament_type": ["PLA", "PLA", "PLA", "PLA"], "filament_sub_type": ["Basic", "SnapSpeed", "Basic", "Basic"], "filament_color_rgba": ["2D892FFF", "2D9E59FF", "17191CFF", "FFFFFFFF"], "filament_exist": [true, true, true, true], "filament_sku": [0, 34068, 0, 0], "filament_official": [true, true, true, true]}""")
    private val filamentDetect = JSONObject("""{"info": [{"VENDOR": "polymaker", "MAIN_TYPE": "PLA", "SUB_TYPE": "Basic", "ARGB_COLOR": 4281174319, "WEIGHT": 1000, "SKU": 0, "OFFICIAL": true, "CARD_UID": [4, 127, 254, 166, 141, 38, 129], "CARD_TYPE": "NTAG"}, {"VENDOR": "Snapmaker", "MAIN_TYPE": "PLA", "SUB_TYPE": "SnapSpeed", "ARGB_COLOR": 4281179737, "WEIGHT": 1000, "SKU": 34068, "OFFICIAL": true, "CARD_UID": [176, 219, 249, 105], "CARD_TYPE": "M1"}, {"VENDOR": "ELEGOO", "MAIN_TYPE": "PLA", "SUB_TYPE": "Basic", "ARGB_COLOR": 4279703836, "WEIGHT": 1000, "SKU": 0, "OFFICIAL": true, "CARD_UID": [4, 147, 254, 166, 141, 38, 129], "CARD_TYPE": "NTAG"}, {"VENDOR": "Gryddle", "MAIN_TYPE": "PLA", "SUB_TYPE": "Basic", "ARGB_COLOR": 4294967295, "WEIGHT": 1000, "SKU": 0, "OFFICIAL": true, "CARD_UID": [4, 110, 254, 166, 141, 38, 129], "CARD_TYPE": "NTAG"}]}""")

    @Test fun nozzleReadsTheFourToolheads() {
        val slots = FilamentLanes.fromU1TaskConfig(taskConfig, "extruder")!!
        assertEquals(listOf(0, 1, 2, 3), slots.map { it.tool })
        assertEquals(listOf("#2D892F", "#2D9E59", "#17191C", "#FFFFFF"), slots.map { it.colorHex })
        assertEquals(listOf("polymaker", "Snapmaker", "ELEGOO", "Gryddle"), slots.map { it.vendor })
        assertTrue(slots.all { it.material == "PLA" && it.loaded })
        assertEquals(listOf(true, false, false, false), slots.map { it.active })
    }

    @Test fun tagUidsComeFromFilamentDetect() {
        val uids = U1Tags.cardUids(filamentDetect)
        assertEquals("047FFEA68D268 1".replace(" ", ""), uids[0]) // 7-byte NTAG UID [4,127,254,166,141,38,129]
        assertEquals("B0DBF969", uids[1])                         // 4-byte M1 UID, the Snapmaker SnapSpeed spool
        assertEquals(4, uids.size)
        assertTrue(uids.values.all { it.length == 8 || it.length == 14 })
    }

    @Test fun inventoryTaggedSpoolsBindByTagNotByColour() {
        val slots = FilamentLanes.fromU1TaskConfig(taskConfig, "extruder")!!
        val uids = U1Tags.cardUids(filamentDetect)
        // Two inventory spools with near-identical greens: only the tag tells them apart. The wrong one is the better colour match for slot 0.
        val inv = listOf(
            InventorySpool("look-alike", "assumed", "Other", "PLA", "#2D892F", 1000.0),
            InventorySpool("mine", "assumed", "polymaker", "PLA", "#2E8A30", 800.0, tagUid = uids[0]),
            InventorySpool("snap", "assumed", "Snapmaker", "PLA", "#2D9E59", 1000.0, tagUid = uids[1]))
        val r = SpoolBinding.bind(slots, inv, slotTagUids = uids)
        assertEquals("mine", r.forTool(0)!!.spool.id); assertEquals(BindMethod.TAG, r.forTool(0)!!.method)
        assertEquals("snap", r.forTool(1)!!.spool.id); assertEquals(BindMethod.TAG, r.forTool(1)!!.method)
        assertNotEquals("look-alike", r.forTool(0)!!.spool.id)
    }
}
