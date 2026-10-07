package com.nozzleitall.project

import org.junit.Assert.*
import org.junit.Test

class ColorSimplifyTest {
    /** A flat n x n grid of unit squares (2 triangles each) in the XY plane, 1 mm cells. */
    private fun grid(n: Int, paintOf: (cell: Int) -> Int?): Mesh {
        val v = ArrayList<Float>(); for (y in 0..n) for (x in 0..n) { v += x.toFloat(); v += y.toFloat(); v += 0f }
        val tri = ArrayList<Int>(); val paint = ArrayList<String?>()
        for (y in 0 until n) for (x in 0 until n) {
            val a = y * (n + 1) + x; val b = a + 1; val c = a + n + 1; val d = c + 1
            val p = paintOf(y * n + x)?.let { Paint.whole(it) }
            tri += listOf(a, b, d); paint += p; tri += listOf(a, d, c); paint += p
        }
        return Mesh(v.toFloatArray(), tri.toIntArray(), paint.toTypedArray())
    }

    @Test fun removesAnIslandAndKeepsLargeRegions() {
        val n = 10; val island = 5 * n + 5
        val m = grid(n) { c -> if (c == island) 3 else if (c % n < 5) 1 else 2 } // left half 1, right half 2, one cell of 3
        val r = ColorSimplify.simplify(m, own = 1, minAreaMm2 = 3.0)
        assertEquals(3, r.regionsBefore); assertEquals(2, r.regionsAfter)
        assertEquals(2, r.trianglesRepainted) // the island's two triangles
        assertTrue(r.changedAreaFraction in 0.009..0.011) // 1 of 100 cells
        val states = r.mesh.paint!!.map { it?.let { s -> ColorCost.dominantState(s, 1) } ?: 1 }.toSet()
        assertEquals(setOf(1, 2), states)
    }

    @Test fun islandJoinsTheNeighbourItSharesMostBorderWith() {
        val n = 10
        // A 2x1 island (state 3): 1 unit of border with the state-1 block, 5 units with state 2.
        val cells = setOf(4 * n + 4, 4 * n + 5)
        val m = grid(n) { c -> when { c in cells -> 3; c % n < 4 -> 1; else -> 2 } } // a large state-1 block to the left, state 2 elsewhere
        val r = ColorSimplify.simplify(m, own = 2, minAreaMm2 = 5.0)
        assertTrue(r.mesh.paint!!.none { it != null && ColorCost.dominantState(it, 2) == 3 })
        // island cells took state 2 (longest shared border), so no triangle in them is painted 1 or 3
        val islandTris = cells.flatMap { listOf(it * 2, it * 2 + 1) }
        assertTrue(islandTris.all { r.mesh.paint!![it] == null }) // state 2 == own -> unpainted
    }

    @Test fun adjacentSmallRegionsDoNotSwapColours() {
        val n = 10
        val m = grid(n) { c -> when (c) { 44 -> 3; 45 -> 4; else -> 2 } } // two touching single-cell islands in a sea of 2
        val r = ColorSimplify.simplify(m, own = 2, minAreaMm2 = 3.0)
        assertEquals(1, r.regionsAfter)
        assertTrue(r.mesh.paint == null)
    }

    @Test fun nothingSmallMeansNothingChanges() {
        val m = grid(8) { c -> if (c % 8 < 4) 1 else 2 }
        val r = ColorSimplify.simplify(m, own = 1, minAreaMm2 = 3.0)
        assertEquals(0, r.trianglesRepainted); assertEquals(0.0, r.changedAreaFraction, 0.0)
    }

    @Test fun layerEstimateCountsExtraColoursPerLayer() {
        // Vertical strip 1 mm wide, 4 mm tall, painted 1 (bottom half) / 2 (top half); one change where the colours meet is not per layer.
        val v = floatArrayOf(0f,0f,0f, 1f,0f,0f, 1f,0f,4f, 0f,0f,4f)
        val bottom = Mesh(v, intArrayOf(0,1,2, 0,2,3), arrayOf(Paint.whole(2), Paint.whole(2)))
        assertEquals(0, ColorCost.estimateChanges(bottom, own = 2, layerHeight = 1.0)) // a single colour never changes
        val mixed = Mesh(v, intArrayOf(0,1,2, 0,2,3), arrayOf(Paint.whole(2), null)) // 2 and own(1) both span every layer
        assertEquals(3, ColorCost.estimateChanges(mixed, own = 1, layerHeight = 1.0) - 1) // 4 layers x (2-1) = 4 changes (-1 for the assertion form)
    }
}
