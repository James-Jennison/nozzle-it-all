package com.nozzleitall.desktop

import com.nozzleitall.desktop.loop.LoopCheck
import com.nozzleitall.desktop.prepare.MeshIO
import com.nozzleitall.desktop.prepare.PrepItem
import com.nozzleitall.project.Mesh
import com.nozzleitall.project.ProjectManifest
import com.nozzleitall.project.SourceFilament
import net.jamesjennison.klippercompanion.InventorySpool
import net.jamesjennison.klippercompanion.IssueCode
import net.jamesjennison.klippercompanion.Severity
import org.junit.Assert.*
import org.junit.Test
import java.io.File

class LoopCheckTest {
    private val root = generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, "settings.gradle.kts").isFile }

    /** The 20 mm test cube with its top face painted the file's filament 2 and everything else the object's own. */
    private fun paintedCube(): Mesh {
        val cube = MeshIO.readStl(File(root, "site-src/assets/test-cube-20mm.stl").readBytes())
        val b = cube.bounds()
        val paint = Array<String?>(cube.triangleCount) { k ->
            val zs = (0..2).map { cube.vertices[cube.triangles[k * 3 + it] * 3 + 2] }
            if (zs.all { it >= b[5] - 1e-3f }) "8" else null
        }
        return Mesh(cube.vertices, cube.triangles, paint)
    }

    private fun item(paintSlots: List<Int> = listOf(1, 2), designColours: List<String?> = listOf("#F5BEC5", "#FFFFFF"), type: String = "PLA") =
        PrepItem(1, "cube", paintedCube(), 135f, 135f, paintSlots = paintSlots,
            sources = designColours.mapIndexed { i, c -> SourceFilament(i + 1, c, type, null) }).also { it.ownFilament = 1 }

    // The COSMOS's lanes as captured on 2026-10-07: pink, white, near-black, grey PLA.
    private fun loaded(vararg types: String?): List<ProjectManifest.MaterialSlot> {
        val colours = listOf("#F5BEC5", "#FFFFFF", "#212121", "#929292")
        return types.mapIndexed { i, t -> ProjectManifest.MaterialSlot(i + 1, t, "Elegoo", null, if (t == null) null else colours[i], i) }
    }

    private fun shelf(g: Double = 1000.0) = listOf("#F5BEC5", "#FFFFFF", "#212121", "#929292").mapIndexed { i, c -> InventorySpool("s$i", "test", "Elegoo", "PLA", c, g) }

    @Test fun paletteFollowsThePaintToItsSlot() {
        val palette = LoopCheck.paletteOf(listOf(item(paintSlots = listOf(1, 3))), gramsPerTool = listOf(10.0, 0.0, 4.0, 0.0))
        assertEquals(listOf(0, 2), palette.map { it.tool }) // unpainted -> slot 1 (tool 0); filament 2 -> slot 3 (tool 2)
        assertEquals(listOf(10.0, 4.0), palette.map { it.estimatedG })
        assertEquals(listOf("#F5BEC5", "#FFFFFF"), palette.map { it.colorHex })
    }

    @Test fun matchingLoadoutCanSend() {
        val r = LoopCheck.check(listOf(item()), loaded("PLA", "PLA", "PLA", "PLA"), shelf())
        assertTrue(r.issues.toString(), r.canSend); assertTrue(r.issues.isEmpty())
        assertEquals(4, r.binding.bindings.size)
    }

    @Test fun wrongMaterialInASlotBlocks() {
        val r = LoopCheck.check(listOf(item()), loaded("PLA", "PETG", "PLA", "PLA"), shelf())
        assertFalse(r.canSend)
        assertTrue(r.issues.any { it.tool == 1 && it.code == IssueCode.MATERIAL_MISMATCH && it.severity == Severity.BLOCK })
    }

    @Test fun emptySlotBlocks() {
        val r = LoopCheck.check(listOf(item()), loaded("PLA", null, "PLA", "PLA"), shelf())
        assertFalse(r.canSend); assertTrue(r.issues.any { it.tool == 1 && it.code == IssueCode.SLOT_EMPTY })
    }

    @Test fun aSpoolThatWillRunOutBlocksOnlyOnceTheSliceGivesGrams() {
        val low = shelf().map { if (it.id == "s1") it.copy(remainingG = 15.0) else it }
        assertTrue("no grams yet, nothing to compare", LoopCheck.check(listOf(item()), loaded("PLA", "PLA", "PLA", "PLA"), low).canSend)
        val r = LoopCheck.check(listOf(item()), loaded("PLA", "PLA", "PLA", "PLA"), low, gramsPerTool = listOf(5.0, 12.0, 0.0, 0.0))
        assertFalse(r.canSend)
        assertEquals(listOf(IssueCode.SPOOL_TOO_LOW), r.issues.filter { it.severity == Severity.BLOCK }.map { it.code })
    }

    @Test fun differentLoadedColourIsOnlyAWarning() {
        val r = LoopCheck.check(listOf(item(designColours = listOf("#C31612", "#3390AE"))), loaded("PLA", "PLA", "PLA", "PLA"), shelf())
        assertTrue(r.canSend)
        assertEquals(setOf(0, 1), r.issues.filter { it.code == IssueCode.COLOR_DIFFERS }.map { it.tool }.toSet())
    }

    @Test fun noDesignColoursMeansNoColourCheck() {
        // A file from SLICER_HANDOFF carries no palette: only slots, materials and spools can be checked.
        val r = LoopCheck.check(listOf(item(designColours = listOf(null, null))), loaded("PLA", "PLA", "PLA", "PLA"), shelf())
        assertTrue(r.issues.toString(), r.issues.isEmpty())
    }

    @Test fun noInventoryIsInformationNotAFailure() {
        val r = LoopCheck.check(listOf(item()), loaded("PLA", "PLA", "PLA", "PLA"), emptyList(), gramsPerTool = listOf(5.0, 5.0, 0.0, 0.0))
        assertTrue(r.canSend); assertTrue(r.issues.all { it.code == IssueCode.NO_SPOOL_BOUND })
    }
}
