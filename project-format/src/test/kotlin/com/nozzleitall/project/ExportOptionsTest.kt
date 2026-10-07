package com.nozzleitall.project

import java.io.File
import java.util.zip.ZipFile
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test

class ExportOptionsTest {
    private fun cube(): Project3mf {
        val v = floatArrayOf(0f,0f,0f, 10f,0f,0f, 10f,10f,0f, 0f,10f,0f, 0f,0f,10f, 10f,0f,10f, 10f,10f,10f, 0f,10f,10f)
        val t = intArrayOf(0,2,1, 0,3,2, 4,5,6, 4,6,7, 0,1,5, 0,5,4, 1,2,6, 1,6,5, 2,3,7, 2,7,6, 3,0,4, 3,4,7)
        val paint = arrayOfNulls<String>(12).also { it[0] = "8"; it[1] = "4"; it[2] = "0C" ; it[3] = Paint.encode(Paint.Node.Leaf(2)) }
        val f = listOf(SourceFilament(1, "#C31612", "PLA", null), SourceFilament(2, "#3390AE", "PLA", null), SourceFilament(3, "#F4BF1B", "PETG", null))
        return Project3mf(listOf(ModelObject(1, "cube", Mesh(v, t, paint))), filaments = f,
            passthrough = mapOf("Metadata/project_settings.config" to """{"filament_colour":["#111111"],"line_width":["0"]}""".toByteArray()))
    }
    private fun entries(b: ByteArray): Map<String, String> {
        val f = File.createTempFile("exo", ".3mf"); f.writeBytes(b)
        return ZipFile(f).use { z -> z.entries().asSequence().associate { it.name to z.getInputStream(it).readBytes().toString(Charsets.UTF_8) } }.also { f.delete() }
    }

    @Test fun defaultsAreUnchanged() {
        val e = entries(ThreeMf.write(cube()))
        assertTrue(e["Metadata/project_settings.config"]!!.contains("line_width"))
        assertFalse(e[ThreeMf.MODEL_PATH]!!.contains("basematerials"))
    }
    @Test fun omitDropsProfile() {
        assertNull(entries(ThreeMf.write(cube(), ExportOptions(ProfilePolicy.OMIT)))["Metadata/project_settings.config"])
    }
    @Test fun slicerHandoffOmitsProfile() {
        assertNull(entries(ThreeMf.write(cube(), ExportOptions.SLICER_HANDOFF))["Metadata/project_settings.config"])
    }
    @Test fun filamentsOnlyWritesPaletteAndNothingElse() {
        val b = ThreeMf.write(cube(), ExportOptions(ProfilePolicy.FILAMENTS_ONLY))
        val s = entries(b)["Metadata/project_settings.config"]!!
        assertFalse(s.contains("line_width"))
        val back = ThreeMf.read(java.io.ByteArrayInputStream(b))
        assertEquals(listOf("#C31612", "#3390AE", "#F4BF1B"), back.filaments.map { it.colorHex })
        assertEquals(listOf("PLA", "PLA", "PETG"), back.filaments.map { it.type })
    }
    @Test fun baseMaterialsWritePerTriangleP1AndStillRoundTrip() {
        val b = ThreeMf.write(cube(), ExportOptions(ProfilePolicy.FILAMENTS_ONLY, baseMaterials = true))
        val m = entries(b)[ThreeMf.MODEL_PATH]!!
        assertTrue(m.contains("<basematerials id=\"2\">"))
        assertTrue(m.contains("displaycolor=\"#C31612FF\""))
        assertTrue(m.contains("p1=\"1\"")) // state 2 -> second base
        val back = ThreeMf.read(java.io.ByteArrayInputStream(b))
        // The reader normalises paint equal to the object's own filament (state 1 here) to unpainted.
        assertEquals(cube().objects[0].mesh.paint!!.map { if (it == "4") null else it }, back.objects[0].mesh.paint!!.toList())
    }

    /** Writes slicer-test variants of every E7 file to E7_OUT (skipped when unset). */
    @Test fun generateE7Variants() {
        val dir = System.getenv("E7_DIR"); val out = System.getenv("E7_OUT"); assumeTrue(dir != null && out != null)
        File(out).mkdirs()
        for (f in File(dir).listFiles { x -> x.name.matches(Regex("0[567]_.*\\.3mf")) }!!.sortedBy { it.name }) {
            val p = ThreeMf.read(f); val base = f.nameWithoutExtension
            File(out, "${base}__omit.3mf").writeBytes(ThreeMf.write(p, ExportOptions(ProfilePolicy.OMIT)))
            File(out, "${base}__filaments.3mf").writeBytes(ThreeMf.write(p, ExportOptions(ProfilePolicy.FILAMENTS_ONLY)))
            File(out, "${base}__filaments_bm.3mf").writeBytes(ThreeMf.write(p, ExportOptions(ProfilePolicy.FILAMENTS_ONLY, true)))
        }
    }
}
