package com.nozzleitall.project

import java.io.File
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Builds the ForgeMatter COSMOS dry-run piece: a welded, watertight 20x20x24 mm block in four 6 mm colour bands. */
object TestPiece {
    /** Block with every face split into 1 mm cells, shared vertices welded by position, band k (1..4) = state k painted on triangles by height. */
    fun bands(w: Int = 20, d: Int = 20, h: Int = 24, bands: Int = 4): Mesh {
        val bandH = h.toDouble() / bands
        return painted(w, d, h) { _, _, z -> (z / bandH).toInt().coerceIn(0, bands - 1) + 1 }
    }

    /** Same welded block; [state] gives the filament (1 = the object's own, left unpainted) at a triangle's centroid. */
    fun painted(w: Int, d: Int, h: Int, state: (Double, Double, Double) -> Int): Mesh {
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
        val paint = arrayOfNulls<String>(t.size / 3)
        for (i in paint.indices) {
            fun c(k: Int) = (v[t[i * 3] * 3 + k] + v[t[i * 3 + 1] * 3 + k] + v[t[i * 3 + 2] * 3 + k]) / 3.0
            val st = state(c(0), c(1), c(2))
            paint[i] = if (st == 1) null else Paint.whole(st) // filament 1 = the object's own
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
        println("TP wrote cosmos_bands.3mf ${bytes.size} bytes, ${back.objects[0].mesh.triangles.size / 3} triangles, est changes ${ColorCost.estimateChanges(back.objects[0].mesh, 1)}")
    }

    /** ForgeMatter scale test: the four-band block at SCALE_DIMS (default 68x68x64 mm), sized so each colour uses well over 20 g (the owner's first 48x48x60 slice gave 11-12 g per colour). */
    @Test fun writeScaleTestFile() {
        val out = System.getenv("SCALE_OUT"); assumeTrue(out != null)
        File(out).mkdirs()
        val (w, d, h) = (System.getenv("SCALE_DIMS") ?: "68x68x64").split('x').map { it.toInt() }
        val name = "cosmos_bands_${w}x${d}x$h"
        val project = Project3mf(listOf(ModelObject(1, name, TestPiece.bands(w, d, h, 4), filament = 1)),
            filaments = colours.mapIndexed { i, c -> SourceFilament(i + 1, c, "PLA", null) })
        val bytes = ThreeMf.write(project, ExportOptions.SLICER_HANDOFF)
        File(out, "$name.3mf").writeBytes(bytes)
        val back = ThreeMf.read(java.io.ByteArrayInputStream(bytes))
        assertEquals(project.objects[0].mesh.paint!!.map { if (it == Paint.whole(1)) null else it }, back.objects[0].mesh.paint!!.toList())
        println("TP wrote $name.3mf ${bytes.size} bytes, ${back.objects[0].mesh.triangles.size / 3} triangles, est changes ${ColorCost.estimateChanges(back.objects[0].mesh, 1)}")
    }

    /** Synthetic corpus for estimator validation (written when E7_OUT is set): patterns that stress per-layer colour counts differently. */
    @Test fun writeSyntheticCorpus() {
        val out = System.getenv("CORPUS_OUT"); assumeTrue(out != null)
        File(out).mkdirs()
        fun put(name: String, m: Mesh) = File(out, "$name.3mf").writeBytes(ThreeMf.write(Project3mf(listOf(ModelObject(1, name, m, filament = 1))), ExportOptions.SLICER_HANDOFF))
        put("syn_bands2", TestPiece.bands(bands = 2))
        put("syn_bands3", TestPiece.bands(bands = 3))
        put("syn_bands4_tall", TestPiece.bands(20, 20, 48, 4))
        put("syn_stripes4", TestPiece.painted(20, 20, 24) { x, _, _ -> (x / 5.0).toInt().coerceIn(0, 3) + 1 })
        put("syn_stripes2", TestPiece.painted(20, 20, 24) { x, _, _ -> if (x < 10.0) 1 else 2 })
        put("syn_checker3", TestPiece.painted(20, 20, 24) { x, y, _ -> ((x / 5.0).toInt() + (y / 5.0).toInt()) % 3 + 1 })
        put("syn_diag_bands", TestPiece.painted(20, 20, 24) { x, _, z -> (((z + x) / 6.0).toInt() % 4) + 1 })
        put("syn_top_cap", TestPiece.painted(20, 20, 24) { _, _, z -> if (z > 21.0) 2 else 1 })
    }
}
