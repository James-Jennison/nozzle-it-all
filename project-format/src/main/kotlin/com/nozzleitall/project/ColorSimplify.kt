package com.nozzleitall.project

import kotlin.math.sqrt

/**
 * ForgeMatter prototype, Stage 4: fewer, larger colour regions. Small same-colour islands of triangles are repainted with the
 * colour of the neighbour they share the longest border with, which cuts filament changes (see [ColorCost]) at a known colour
 * error. Pure; no I/O. Sub-triangle paint is reduced to each triangle's dominant colour (that detail is what makes AI-generated
 * models expensive), so the result is whole-triangle paint only.
 *
 * Limits of this prototype: triangles sharing a vertex *index* are neighbours (an unwelded mesh simplifies less), and
 * at most 2^20 vertices / 2^23 triangles.
 */
object ColorSimplify {
    data class Result(
        val mesh: Mesh,
        val regionsBefore: Int,
        val regionsAfter: Int,
        val trianglesRepainted: Int,
        /** Share of the surface area whose colour differs from the original dominant colour. */
        val changedAreaFraction: Double,
    )

    fun simplify(mesh: Mesh, own: Int, minAreaMm2: Double, maxPasses: Int = 6): Result {
        val t = mesh.triangles; val v = mesh.vertices
        val n = t.size / 3
        require(v.size / 3 < (1 shl 20) && n < (1 shl 23)) { "Mesh too large for the prototype simplifier." }
        val cache = HashMap<String, Int>()
        val original = IntArray(n) { i -> mesh.paint?.getOrNull(i)?.let { c -> cache.getOrPut(c) { ColorCost.dominantState(c, own) } } ?: own }
        val state = original.copyOf()
        val area = DoubleArray(n) { triArea(v, t, it) }
        val nbr = neighbours(t, n)
        fun edgeLen(a: Int, b: Int): Double {
            // length of the edge triangle a shares with b
            var sx = 0.0; var count = 0; var i0 = -1; var i1 = -1
            for (i in 0..2) for (j in 0..2) if (t[a * 3 + i] == t[b * 3 + j]) { if (count == 0) i0 = t[a * 3 + i] else i1 = t[a * 3 + i]; count++ }
            if (count < 2) return 0.0
            val dx = (v[i0 * 3] - v[i1 * 3]).toDouble(); val dy = (v[i0 * 3 + 1] - v[i1 * 3 + 1]).toDouble(); val dz = (v[i0 * 3 + 2] - v[i1 * 3 + 2]).toDouble()
            sx = sqrt(dx * dx + dy * dy + dz * dz); return sx
        }

        var regionsBefore = -1; var regionsAfter = 0
        for (pass in 0 until maxPasses) {
            val comp = components(n, nbr, state)
            val ids = comp.distinct().size
            if (regionsBefore < 0) regionsBefore = ids
            val compArea = HashMap<Int, Double>(); val members = HashMap<Int, ArrayList<Int>>()
            for (i in 0 until n) { compArea.merge(comp[i], area[i], Double::plus); members.getOrPut(comp[i]) { ArrayList() }.add(i) }
            val small = compArea.filterValues { it < minAreaMm2 }.entries.sortedBy { it.value }.map { it.key }
            var moved = 0
            for (c in small) {
                val tris = members[c]!!
                val mine = state[tris[0]]
                val border = HashMap<Int, Double>()
                for (tri in tris) for (k in 0..2) { val o = nbr[tri * 3 + k]; if (o >= 0 && state[o] != mine) border.merge(state[o], edgeLen(tri, o), Double::plus) }
                val best = border.entries.maxByOrNull { it.value }?.key ?: continue
                for (tri in tris) state[tri] = best
                moved += tris.size
            }
            regionsAfter = components(n, nbr, state).distinct().size
            if (moved == 0) break
        }
        if (regionsBefore < 0) regionsBefore = components(n, nbr, state).distinct().size
        if (regionsAfter == 0) regionsAfter = regionsBefore

        var repainted = 0; var changedArea = 0.0; var totalArea = 0.0
        val paint = arrayOfNulls<String>(n)
        for (i in 0 until n) {
            totalArea += area[i]
            if (state[i] != original[i]) { repainted++; changedArea += area[i] }
            paint[i] = if (state[i] == own) null else Paint.whole(state[i])
        }
        return Result(Mesh(mesh.vertices, mesh.triangles, if (paint.any { it != null }) paint else null), regionsBefore, regionsAfter, repainted, if (totalArea > 0) changedArea / totalArea else 0.0)
    }

    private fun triArea(v: FloatArray, t: IntArray, i: Int): Double {
        val a = t[i * 3] * 3; val b = t[i * 3 + 1] * 3; val c = t[i * 3 + 2] * 3
        val ux = (v[b] - v[a]).toDouble(); val uy = (v[b + 1] - v[a + 1]).toDouble(); val uz = (v[b + 2] - v[a + 2]).toDouble()
        val wx = (v[c] - v[a]).toDouble(); val wy = (v[c + 1] - v[a + 1]).toDouble(); val wz = (v[c + 2] - v[a + 2]).toDouble()
        val cx = uy * wz - uz * wy; val cy = uz * wx - ux * wz; val cz = ux * wy - uy * wx
        return 0.5 * sqrt(cx * cx + cy * cy + cz * cz)
    }

    /** Up to three edge-neighbours per triangle (-1 for none), by shared vertex-index pairs. */
    internal fun neighbours(t: IntArray, n: Int): IntArray {
        val keys = LongArray(n * 3)
        for (i in 0 until n) for (e in 0..2) {
            val a = t[i * 3 + e]; val b = t[i * 3 + (e + 1) % 3]
            val lo = minOf(a, b).toLong(); val hi = maxOf(a, b).toLong()
            keys[i * 3 + e] = ((lo shl 20 or hi) shl 23) or i.toLong()
        }
        keys.sort()
        val nbr = IntArray(n * 3) { -1 }
        fun add(a: Int, b: Int) { for (k in 0..2) { if (nbr[a * 3 + k] == b) return; if (nbr[a * 3 + k] < 0) { nbr[a * 3 + k] = b; return } } }
        var i = 0
        while (i < keys.size) {
            var j = i
            while (j + 1 < keys.size && keys[j + 1] ushr 23 == keys[i] ushr 23) j++
            if (j > i) for (p in i..j) for (q in p + 1..j) { val a = (keys[p] and 0x7FFFFF).toInt(); val b = (keys[q] and 0x7FFFFF).toInt(); if (a != b) { add(a, b); add(b, a) } }
            i = j + 1
        }
        return nbr
    }

    /** Connected components of same-state neighbours; returns a representative triangle id per triangle. */
    internal fun components(n: Int, nbr: IntArray, state: IntArray): IntArray {
        val parent = IntArray(n) { it }
        fun find(x: Int): Int { var r = x; while (parent[r] != r) r = parent[r]; var c = x; while (parent[c] != r) { val nx = parent[c]; parent[c] = r; c = nx }; return r }
        for (i in 0 until n) for (k in 0..2) { val o = nbr[i * 3 + k]; if (o > i && state[o] == state[i]) { val a = find(i); val b = find(o); if (a != b) parent[maxOf(a, b)] = minOf(a, b) } }
        return IntArray(n) { find(it) }
    }
}
