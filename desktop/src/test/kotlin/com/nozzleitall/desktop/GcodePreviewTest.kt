package com.nozzleitall.desktop

import com.nozzleitall.desktop.prepare.GcodePreview
import org.junit.Assert.*
import org.junit.Test
import java.io.File

class GcodePreviewTest {
    private fun preview(gcode: String): GcodePreview { val f = File.createTempFile("preview", ".gcode"); f.writeText(gcode); return try { GcodePreview.parse(f) } finally { f.delete() } }

    private val sample = """
        ;LAYER_CHANGE
        G1 Z0.2 F600
        ;TYPE:Outer wall
        G1 X0 Y0 F3000
        G1 X10 Y0 E1 F1800
        ;TYPE:Sparse infill
        G1 X10 Y10 E2 F6000
        T1
        ;TYPE:Wipe tower
        G1 X0 Y10 E3 F3600
        ;LAYER_CHANGE
        G1 Z0.4
        ;TYPE:Top surface
        G1 X0 Y0 E4
    """.trimIndent()

    @Test fun lineTypesAreReadFromTypeComments() {
        val p = preview(sample)
        val names = p.layers.flatMap { l -> l.kinds.map { GcodePreview.FEATURES.getOrNull(it.toInt())?.first } }
        assertEquals(listOf("Outer wall", "Sparse infill", "Prime tower", "Top surface"), names)
    }

    @Test fun speedsAreMillimetresPerSecond() {
        val p = preview(sample)
        assertEquals(listOf(30f, 100f, 60f), p.layers[0].speeds.toList())
        assertEquals(30f to 100f, p.speedRange)
    }

    @Test fun theToolsUsedAreListed() = assertEquals(listOf(0, 1), preview(sample).toolsUsed)

    @Test fun repeatedSpacesInSlicerMovesStillProducePreviewSegments() {
        val parsed = preview(";LAYER_CHANGE\nG1 X0 Y0 F3000\nG1  X10 Y0  E1 F1800\n")
        assertEquals(1, parsed.layers.size)
        assertEquals(1, parsed.layers.single().count)
        assertEquals(listOf(0f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
    }

    @Test fun tabsAndMixedSpacingInSlicerMovesProducePreviewSegments() {
        val parsed = preview(";LAYER_CHANGE\nG1\tX0 Y0 F3000\nG1 \tX10\tY0  E1 F1800\n")
        assertEquals(1, parsed.layers.single().count)
        assertEquals(listOf(0f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
    }

    @Test fun compactGcodeWordsProducePreviewSegments() {
        val parsed = preview(";LAYER_CHANGE\nG1X0Y0F3000\nG1X10Y0E1F1800\n")
        assertEquals(1, parsed.layers.single().count)
        assertEquals(listOf(0f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
    }

    @Test fun nonFiniteAndMalformedCoordinatesSkipTheWholeMove() {
        val parsed = preview(";LAYER_CHANGE\nG92ENaN\nG1 XNaN Y10 E1\nG1 X1e40 Y10 E1\nG1 Xbad Y10 E1\nG1 X10 Y0 E1\n")
        assertEquals(1, parsed.layers.single().count)
        assertEquals(listOf(0f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
        assertTrue(parsed.layers.single().segments.all(Float::isFinite))
    }

    @Test fun skippedMoveDoesNotChangeFeedOrPosition() {
        val parsed = preview(";LAYER_CHANGE\nG1 X0 Y0 F1800\nG1 F6000 Xbad Y20 E1\nG1 X10 Y0 E1\n")
        assertEquals(listOf(0f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
        assertEquals(listOf(30f), parsed.layers.single().speeds.toList())
    }

    @Test fun relativeCoordinateOverflowSkipsMoveWithoutPoisoningFollowingMove() {
        val parsed = preview(";LAYER_CHANGE\nG91\nG1 X3e38 Y0 F1800\nG1 X3e38 Y0 E1\nG90\nG1 X10 Y0 E1\n")
        assertEquals(1, parsed.layers.single().count)
        assertEquals(listOf(3e38f, 0f, 10f, 0f), parsed.layers.single().segments.toList())
    }

    @Test fun commentOnlyGcodeHasNoDrawableLayers() {
        assertTrue(preview(";LAYER_CHANGE\n; no extrusion\n").layers.isEmpty())
    }

    @Test fun unknownNamesFallBackSensibly() {
        assertEquals(GcodePreview.featureIndex("Wipe tower"), GcodePreview.featureIndex("Prime tower"))
        assertEquals(GcodePreview.OTHER, GcodePreview.featureIndex("Something new"))
        assertEquals(GcodePreview.featureIndex("Bridge"), GcodePreview.featureIndex("Internal bridge"))
    }

    @Test fun theSpeedColourRunsFromBlueToRed() {
        val slow = GcodePreview.speedColour(0f); val fast = GcodePreview.speedColour(1f)
        assertTrue((slow and 0xFF) > (slow shr 16 and 0xFF)); assertTrue((fast shr 16 and 0xFF) > (fast and 0xFF))
    }
}
