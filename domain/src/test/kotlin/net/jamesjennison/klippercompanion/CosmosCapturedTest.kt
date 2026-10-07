package net.jamesjennison.klippercompanion

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

/** Real Moonraker output captured read-only from the owner's Elegoo COSMOS (Centauri Carbon + CANVAS/AFC), 2026-10-07, printer idle. */
class CosmosCapturedTest {
    private val laneData = JSONObject("""{"namespace": "lane_data", "key": null, "value": {"CANVAS_1": {"color": "#F5BEC5", "material": "PLA", "bed_temp": null, "nozzle_temp": 210, "scan_time": "", "td": "", "lane": "0", "extruder_index": 0, "spool_id": null, "weight": 1000.0}, "CANVAS_2": {"color": "#FFFFFF", "material": "PLA", "bed_temp": null, "nozzle_temp": null, "scan_time": "", "td": "", "lane": "1", "extruder_index": 0, "spool_id": null, "weight": 1000}, "CANVAS_3": {"color": "#212121", "material": "PLA", "bed_temp": null, "nozzle_temp": null, "scan_time": "", "td": "", "lane": "2", "extruder_index": 0, "spool_id": null, "weight": 1000}, "CANVAS_4": {"color": "#929292", "material": "PLA", "bed_temp": null, "nozzle_temp": null, "scan_time": "", "td": "", "lane": "3", "extruder_index": 0, "spool_id": null, "weight": 1000}}}""")
    private val objects = JSONObject("""{"AFC": {"current_load": "CANVAS_1"}, "mmu": {}}""")

    @Test fun nozzleReadsTheFourCanvasLanes() {
        val status = FilamentLanes.read(laneData, objects)
        assertEquals("Filament changer lanes (AFC)", status.source)
        assertEquals(listOf(0, 1, 2, 3), status.slots.map { it.tool })
        assertEquals(listOf("#F5BEC5", "#FFFFFF", "#212121", "#929292"), status.slots.map { it.colorHex })
        assertTrue(status.slots.all { it.material == "PLA" && it.loaded })
        assertEquals(listOf(true, false, false, false), status.slots.map { it.active }) // AFC current_load = CANVAS_1
    }

    @Test fun robotPaletteAgainstTheRealLoadout() {
        val slots = FilamentLanes.read(laneData, objects).slots
        val robot = listOf(PaletteEntry(0, "#C31612", "PLA", 15.4), PaletteEntry(1, "#3390AE", "PLA", 10.9), PaletteEntry(2, "#F4BF1B", "PLA", 13.4), PaletteEntry(3, "#484444", "PLA", 17.6))
        // A shelf matching what is loaded (spools the owner would register), 1000 g nominal as the printer reports.
        val shelf = slots.map { InventorySpool("s${it.tool}", "test", "Panchroma", "PLA", it.colorHex, 1000.0) }
        val binding = SpoolBinding.bind(slots, shelf)
        assertEquals(4, binding.bindings.size); assertTrue(binding.bindings.all { it.confidence == BindConfidence.EXACT })
        val issues = PaletteValidation.validate(robot, slots, binding)
        // The design's red/blue/yellow are not what is loaded (pink/white/black/grey): every slot is flagged, none blocks.
        assertEquals(setOf(0, 1, 2, 3), issues.filter { it.code == IssueCode.COLOR_DIFFERS }.map { it.tool }.toSet())
        assertTrue(PaletteValidation.canPrint(issues))
    }
}

class CosmosDryRunTest {
    @Test fun bandsPieceMatchesTheLoadoutExactly() {
        val lane = JSONObject("""{"value":{"CANVAS_1":{"color":"#F5BEC5","material":"PLA","lane":"0"},"CANVAS_2":{"color":"#FFFFFF","material":"PLA","lane":"1"},"CANVAS_3":{"color":"#212121","material":"PLA","lane":"2"},"CANVAS_4":{"color":"#929292","material":"PLA","lane":"3"}}}""")
        val slots = FilamentLanes.read(lane, JSONObject("""{"AFC":{"current_load":"CANVAS_1"}}""")).slots
        val palette = slots.map { PaletteEntry(it.tool, it.colorHex, "PLA", 20.0) }
        val shelf = slots.map { InventorySpool("placeholder-${it.tool}", "assumed", null, "PLA", it.colorHex, 1000.0) } // nominal, from lane_data
        val binding = SpoolBinding.bind(slots, shelf)
        val issues = PaletteValidation.validate(palette, slots, binding)
        assertTrue(issues.toString(), issues.isEmpty())
    }
}
