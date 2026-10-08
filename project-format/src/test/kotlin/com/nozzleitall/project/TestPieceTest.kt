package com.nozzleitall.project

import java.io.File
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Builds the ForgeMatter COSMOS dry-run piece: a welded, watertight 20x20x24 mm block in four 6 mm colour bands. */
object TestPiece {
    /** Block with every face split into 1 mm cells, shared vertices welded by position, band k (1..4) = state k painted on triangles by height. */
    fun bands(w: Int = 20, d: Int = 20, h: Int = 24, bands: Int = 4): Mesh {
        val verts = ArrayList<Float>(); val index = HashMap<Triple<Int, Int, Int>, Int>()
        fun vid(x: Int, y: Int, z: Int) = index.getOrPut(Triple(x, y, z)) { verts += x.toFloat(); verts += y.toFloat(); verts += z.toFloat(); index.size }
        val tris = ArrayList<Int>()
        fun quad(a: Triple<Int, Int, Int>, b: Triple<Int, Int, Int>, c: Triple<Int, Int, Int>, e: Triple<Int, Int, Int>) {
            val i = vid(a.first, a.second, a.third); val j = vid(b.first, b.second, b.third); val k = vid(c.first, c.second, c.third); val l = vid(e.first, e.second, e.third)
            tris += listOf(i, j, k); tris += listOf(i, k, l)
        }
        // Counter-clockwise seen from outside.
        for (x in 0 until w) for (y in 0 until d) {
            quad(Triple(x, y, 0), Triple(x, y + 1, 0), Triple(x + 1, y + 1, 0), Triple(x + 1, y, 0)) // bottom, normal -z
            quad(Triple(x, y, h), Triple(x + 1, y, h), Triple(x + 1, y + 1, h), Triple(x, y + 1, h)) // top, +z
        }
        for (x in 0 until w) for (z in 0 until h) {
            quad(Triple(x, 0, z), Triple(x + 1, 0, z), Triple(x + 1, 0, z + 1), Triple(x, 0, z + 1)) // front, -y
            quad(Triple(x, d, z), Triple(x, d, z + 1), Triple(x + 1, d, z + 1), Triple(x + 1, d, z)) // back, +y
        }
        for (y in 0 until d) for (z in 0 until h) {
            quad(Triple(0, y, z), Triple(0, y, z + 1), Triple(0, y + 1, z + 1), Triple(0, y + 1, z)) // left, -x
            quad(Triple(w, y, z), Triple(w, y + 1, z), Triple(w, y + 1, z + 1), Triple(w, y, z + 1)) // right, +x
        }
        val v = verts.toFloatArray(); val t = tris.toIntArray()
        val bandH = h.toDouble() / bands
        val paint = arrayOfNulls<String>(t.size / 3)
        for (i in paint.indices) {
            val zc = (v[t[i * 3] * 3 + 2] + v[t[i * 3 + 1] * 3 + 2] + v[t[i * 3 + 2] * 3 + 2]) / 3.0
            val band = (zc / bandH).toInt().coerceIn(0, bands - 1) + 1
            paint[i] = if (band == 1) null else Paint.whole(band) // band 1 = filament 1 = the object's own
        }
        return Mesh(v, t, paint)
    }
}

class TestPieceTest {
    private val colours = listOf("#F5BEC5", "#FFFFFF", "#212121", "#929292") // the four lanes loaded in the COSMOS on 2026-10-07

    @Test fun pieceIsWatertightAndBanded() {
        val m = TestPiece.bands()
        val edges = HashMap<Long, Int>()
        for (i in m.triangles.indices step 3) for (e in 0..2) {
            val a = m.triangles[i + e]; val b = m.triangles[i + (e + 1) % 3]
            edges.merge(minOf(a, b).toLong() shl 32 or maxOf(a, b).toLong(), 1, Int::plus)
        }
        assertTrue("every edge shared by exactly two triangles", edges.values.all { it == 2 })
        // Euler: V - E + F = 2 for a closed genus-0 surface
        assertEquals(2, m.vertices.size / 3 - edges.size + m.triangles.size / 3)
        val states = (0 until m.triangles.size / 3).map { i -> m.paint!![i]?.let { ColorCost.dominantState(it, 1) } ?: 1 }.toSet()
        assertEquals(setOf(1, 2, 3, 4), states)
        // 4 bands, 6 layers' worth each at 0.2 mm: 3 band boundaries -> 3 changes by the estimator
        assertEquals(3, ColorCost.estimateChanges(m, own = 1))
    }

    @Test fun writeDryRunFile() {
        val out = System.getenv("E7_OUT"); assumeTrue(out != null)
        File(out).mkdirs()
        val project = Project3mf(listOf(ModelObject(1, "bands", TestPiece.bands(), filament = 1)),
            filaments = colours.mapIndexed { i, c -> SourceFilament(i + 1, c, "PLA", null) })
        val bytes = ThreeMf.write(project, ExportOptions.SLICER_HANDOFF)
        File(out, "cosmos_bands.3mf").writeBytes(bytes)
        val back = ThreeMf.read(java.io.ByteArrayInputStream(bytes))
        assertEquals(project.objects[0].mesh.paint!!.map { if (it == Paint.whole(1)) null else it }, back.objects[0].mesh.paint!!.toList())
        // Same piece for the Snapmaker U1's loadout read on 2026-10-08 (slots 1-4: polymaker green, Snapmaker green, ELEGOO black, Gryddle white).
        val u1 = project.copy(filaments = listOf("#2D892F", "#2D9E59", "#17191C", "#FFFFFF").mapIndexed { i, c -> SourceFilament(i + 1, c, "PLA", null) })
        File(out, "u1_bands.3mf").writeBytes(ThreeMf.write(u1, ExportOptions.SLICER_HANDOFF))
        println("TP wrote cosmos_bands.3mf ${bytes.size} bytes, ${back.objects[0].mesh.triangles.size / 3} triangles, est changes ${ColorCost.estimateChanges(back.objects[0].mesh, 1)}")
    }
}
