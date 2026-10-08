package com.nozzleitall.adapter.paxx

import com.nozzleitall.printer.*
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

/** The U1's tag UIDs reach the toolhead status. The values are the owner's real PAXX U1 (captured read-only 2026-10-08), trimmed to what the parser reads. */
class U1TagStatusTest {
    private val result = JSONObject("""{"status": {
        "webhooks": {"state": "ready", "state_message": ""}, "print_stats": {"state": "standby", "filename": ""},
        "toolhead": {"extruder": "extruder"},
        "extruder": {"temperature": 25.0, "target": 0.0, "nozzle_diameter": 0.4}, "extruder1": {"temperature": 25.0, "target": 0.0, "nozzle_diameter": 0.4},
        "extruder2": {"temperature": 25.0, "target": 0.0, "nozzle_diameter": 0.4}, "extruder3": {"temperature": 25.0, "target": 0.0, "nozzle_diameter": 0.4},
        "print_task_config": {"filament_vendor": ["polymaker", "Snapmaker", "ELEGOO", "Gryddle"], "filament_type": ["PLA", "PLA", "PLA", "PLA"], "filament_sub_type": ["Basic", "SnapSpeed", "Basic", "Basic"],
            "filament_color_rgba": ["2D892FFF", "2D9E59FF", "17191CFF", "FFFFFFFF"], "filament_exist": [true, true, true, true], "filament_official": [true, true, true, true]},
        "filament_detect": {"info": [{"CARD_UID": [4, 127, 254, 166, 141, 38, 129]}, {"CARD_UID": [176, 219, 249, 105]}, {"CARD_UID": [4, 147, 254, 166, 141, 38, 129]}, {"CARD_UID": [0, 0, 0, 0]}]}}}""")

    @Test fun tagUidsLandOnTheirToolheads() {
        val heads = U1Protocol.parseStatus(result, ConnectionRoute.LAN).toolheads
        assertEquals(listOf("047FFEA68D2681", "B0DBF969", "0493FEA68D2681", null), heads.map { it.material?.tagUid }) // all-zero = no tag read
    }

    @Test fun queryAsksForTheTags() {
        assertEquals("info", U1Protocol.statusQuery["filament_detect"])
    }

    @Test fun aPrinterThatReportsNoTagsStillParses() {
        val bare = JSONObject(result.toString()); bare.getJSONObject("status").remove("filament_detect")
        assertTrue(U1Protocol.parseStatus(bare, ConnectionRoute.LAN).toolheads.all { it.material?.tagUid == null })
    }

    @Test fun tagSurvivesTheAdapterProtocol() {
        val m = Material(vendor = "Snapmaker", type = "PLA", tagUid = "B0DBF969")
        assertEquals("B0DBF969", com.nozzleitall.printer.external.AdapterProtocol.decodeMaterial(com.nozzleitall.printer.external.AdapterProtocol.encode(m)).tagUid)
    }
}
