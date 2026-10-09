package net.jamesjennison.klippercompanion

import org.json.JSONArray
import org.junit.Assert.*
import org.junit.Test

class SpoolBindingTest {
    private fun slot(tool: Int, material: String?, hex: String?, vendor: String? = null) = FilamentSlot(tool, material, hex, vendor)
    private fun spool(id: String, material: String, hex: String, g: Double? = 800.0, vendor: String? = null, tag: String? = null) =
        InventorySpool(id, "test", vendor, material, hex, g, tag)

    // E7 robot palette (cartoon style) as the exported file declares it.
    private val robot = listOf(
        PaletteEntry(0, "#C31612", "PLA", 15.4), PaletteEntry(1, "#3390AE", "PLA", 10.9),
        PaletteEntry(2, "#F4BF1B", "PLA", 13.4), PaletteEntry(3, "#484444", "PLA", 17.6))
    private val u1Slots = listOf(slot(0, "PLA", "#C41713"), slot(1, "PLA", "#3490AE"), slot(2, "PLA", "#F5BF1A"), slot(3, "PLA", "#444444"))
    private val shelf = listOf(
        spool("red", "PLA", "#C41713"), spool("blue", "PLA", "#3490AE"), spool("yellow", "PLA", "#F5BF1A"), spool("black", "PLA", "#444444"),
        spool("white", "PLA", "#FFFFFF"), spool("petg-red", "PETG", "#C41713"))

    @Test fun deltaEBasics() {
        assertEquals(0.0, ColorDistance.deltaE("#C31612", "#C31612")!!, 1e-9)
        assertTrue(ColorDistance.deltaE("#C31612", "#C41713")!! < 1.0)
        assertTrue(ColorDistance.deltaE("#C31612", "#3390AE")!! > 40.0)
        assertNull(ColorDistance.deltaE(null, "#FFFFFF")); assertNull(ColorDistance.deltaE("red", "#FFFFFF"))
        // Sharma/Wu/Dalal CIEDE2000 reference pair: Lab(50,2.6772,-79.7751) vs Lab(50,0,-82.7485) = 2.0425; sRGB stand-ins only need the right order of magnitude.
        assertTrue(ColorDistance.deltaE("#808080", "#858585")!! in 0.5..6.0)
    }

    @Test fun bindsEachSlotToItsSameColourSpool() {
        val r = SpoolBinding.bind(u1Slots, shelf)
        assertEquals(listOf("red", "blue", "yellow", "black"), r.bindings.map { it.spool.id })
        assertTrue(r.bindings.all { it.method == BindMethod.MATCH && it.confidence == BindConfidence.EXACT })
        assertTrue(r.unbound.isEmpty())
    }

    @Test fun neverBindsAcrossMaterialFamilies() {
        val r = SpoolBinding.bind(listOf(slot(0, "PETG", "#C41713")), listOf(spool("red", "PLA", "#C41713")))
        assertTrue(r.bindings.isEmpty()); assertEquals(1, r.unbound.size)
        assertEquals("petg-red", SpoolBinding.bind(listOf(slot(0, "PETG", "#C41713")), shelf).bindings.single().spool.id)
    }

    @Test fun oneSpoolPerSlotAndTheBetterSlotWins() {
        // Two near-identical reds loaded, only one red spool on the shelf plus a worse orange: the exact slot keeps the red.
        val slots = listOf(slot(0, "PLA", "#D02020"), slot(1, "PLA", "#C41713"))
        val inv = listOf(spool("red", "PLA", "#C41713"), spool("orange", "PLA", "#E05A20"))
        val r = SpoolBinding.bind(slots, inv)
        assertEquals("red", r.forTool(1)!!.spool.id)
        assertEquals("orange", r.forTool(0)?.spool?.id)
        assertEquals(2, r.bindings.map { it.spool.id }.toSet().size)
    }

    @Test fun manualBeatsMatchAndIsNeverReused() {
        val r = SpoolBinding.bind(u1Slots, shelf, manual = mapOf(0 to "white"))
        assertEquals("white", r.forTool(0)!!.spool.id); assertEquals(BindMethod.MANUAL, r.forTool(0)!!.method)
        assertEquals(BindConfidence.WEAK, r.forTool(0)!!.confidence)
        assertTrue(r.bindings.filter { it.spool.id == "white" }.size == 1)
        assertEquals("blue", r.forTool(1)!!.spool.id)
    }

    @Test fun tagMatchWinsOverColour() {
        val inv = shelf + spool("tagged", "PLA", "#999999", tag = "04A1B2C3")
        val r = SpoolBinding.bind(u1Slots, inv, slotTagUids = mapOf(0 to "04a1b2c3"))
        assertEquals("tagged", r.forTool(0)!!.spool.id); assertEquals(BindMethod.TAG, r.forTool(0)!!.method)
    }

    @Test fun emptySlotsAndEmptySpoolsAreSkipped() {
        val slots = listOf(slot(0, null, null), slot(1, "PLA", "#C41713"))
        val r = SpoolBinding.bind(slots, listOf(spool("empty", "PLA", "#C41713", g = 0.0)))
        assertTrue(r.bindings.isEmpty()); assertEquals(listOf(1), r.unbound.map { it.tool })
    }

    @Test fun matchingU1PaletteCanPrint() {
        val issues = PaletteValidation.validate(robot, u1Slots, SpoolBinding.bind(u1Slots, shelf))
        assertTrue(issues.toString(), PaletteValidation.canPrint(issues)); assertTrue(issues.isEmpty())
    }

    @Test fun lowSpoolBlocksWithAReserve() {
        val inv = shelf.map { if (it.id == "yellow") it.copy(remainingG = 20.0) else it } // needs 13.4 + 10 reserve = 23.4
        val issues = PaletteValidation.validate(robot, u1Slots, SpoolBinding.bind(u1Slots, inv))
        assertEquals(listOf(IssueCode.SPOOL_TOO_LOW), issues.map { it.code }); assertFalse(PaletteValidation.canPrint(issues))
        assertTrue(issues.single().message.contains("20 g"))
    }

    @Test fun unknownRemainingIsInfoNotBlock() {
        val inv = shelf.map { if (it.id == "blue") it.copy(remainingG = null) else it }
        val issues = PaletteValidation.validate(robot, u1Slots, SpoolBinding.bind(u1Slots, inv))
        assertEquals(listOf(IssueCode.SPOOL_AMOUNT_UNKNOWN), issues.map { it.code }); assertTrue(PaletteValidation.canPrint(issues))
    }

    @Test fun missingEmptyAndWrongMaterialSlotsBlock() {
        val slots = listOf(slot(0, "PETG", "#C41713"), slot(1, null, null), slot(2, "PLA", "#F5BF1A")) // no slot 3 (tool index 3)
        val issues = PaletteValidation.validate(robot, slots, SpoolBinding.bind(slots, shelf))
        val codes = issues.filter { it.severity == Severity.BLOCK }.map { it.tool to it.code }.toSet()
        assertEquals(setOf(0 to IssueCode.MATERIAL_MISMATCH, 1 to IssueCode.SLOT_EMPTY, 3 to IssueCode.NO_SLOT), codes)
    }

    @Test fun differentLoadedColourWarnsButDoesNotBlock() {
        // Owner's COSMOS slots in the Orca test: pink first slot against the design's red.
        val slots = listOf(slot(0, "PLA", "#E8B4B8"), slot(1, "PLA", "#3490AE"), slot(2, "PLA", "#F5BF1A"), slot(3, "PLA", "#444444"))
        val issues = PaletteValidation.validate(robot, slots, SpoolBinding.bind(slots, shelf))
        assertTrue(issues.any { it.tool == 0 && it.code == IssueCode.COLOR_DIFFERS })
        assertTrue(PaletteValidation.canPrint(issues))
    }

    @Test fun spoolmanAdapter() {
        val json = JSONArray("""[{"id":7,"remaining_weight":412.5,"archived":false,"filament":{"name":"Red","material":"PLA","color_hex":"c41713","weight":1000,"vendor":{"name":"Panchroma"}}}]""")
        val s = Spoolman.parseSpools(json).single().toInventorySpool()
        assertEquals("spoolman:7", s.id); assertEquals("#C41713", s.colorHex); assertEquals(412.5, s.remainingG!!, 1e-9); assertEquals("Panchroma", s.vendor)
    }

    // A tag UID names a tag, not a spool (owner's COSMOS: one tag rewritten for four spools; U1 tags can be rewritten too).
    @Test fun aTagThatNoLongerMatchesTheSpoolRecordIsWeakWithAReason() {
        val slots = listOf(FilamentSlot(tool = 0, material = "PETG", colorHex = "#FF0000", vendor = null))
        val inv = listOf(InventorySpool("s1", "test", "Polymaker", "PLA", "#FF0000", 800.0, tagUid = "AA11"))
        val b = SpoolBinding.bind(slots, inv, emptyMap(), mapOf(0 to "aa11")).forTool(0)!!
        assertEquals(BindMethod.TAG, b.method); assertEquals(BindConfidence.WEAK, b.confidence)
        assertTrue(b.note!!, b.note!!.contains("rewritten") && b.note!!.contains("PETG"))
        val issues = PaletteValidation.validate(listOf(PaletteEntry(0, "#FF0000", "PETG")), slots, BindingResult(listOf(b), emptyList()))
        assertTrue(issues.any { it.code == IssueCode.WEAK_BINDING && it.severity == Severity.WARN })
        assertTrue("a weak tag binding warns, it does not block", PaletteValidation.canPrint(issues.filter { it.code == IssueCode.WEAK_BINDING }))
    }

    @Test fun aTagWhoseColourNowDiffersFromTheRecordIsWeakToo() {
        val slots = listOf(FilamentSlot(tool = 0, material = "PLA", colorHex = "#0000FF", vendor = null))
        val inv = listOf(InventorySpool("s1", "test", null, "PLA", "#FF0000", 800.0, tagUid = "AA11"))
        val b = SpoolBinding.bind(slots, inv, emptyMap(), mapOf(0 to "AA11")).forTool(0)!!
        assertEquals(BindConfidence.WEAK, b.confidence); assertTrue(b.note!!.contains("colour differs"))
    }

    @Test fun aTagThatAgreesStaysExact() {
        val slots = listOf(FilamentSlot(tool = 0, material = "PLA", colorHex = "#FF0000", vendor = null))
        val inv = listOf(InventorySpool("s1", "test", null, "PLA", "#FE0101", 800.0, tagUid = "AA11"))
        val b = SpoolBinding.bind(slots, inv, emptyMap(), mapOf(0 to "AA11")).forTool(0)!!
        assertEquals(BindConfidence.EXACT, b.confidence); assertNull(b.note)
    }
}
