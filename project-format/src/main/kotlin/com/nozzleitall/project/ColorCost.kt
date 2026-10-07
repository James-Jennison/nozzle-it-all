package com.nozzleitall.project

/**
 * ForgeMatter prototype, Stage 4: what a colour layout will cost to print, before slicing. Pure; no I/O.
 *
 * A single-nozzle changer (AFC, AMS) or toolchanger (U1) pays for every colour it has to switch to within a layer. Counting
 * the distinct filaments present in each layer's painted surface and summing (k - 1) estimates the filament changes the
 * slicer will schedule. Calibrated against the E7 slices of the same model (see [PurgeModel]); beyond those three data
 * points it is SPECULATIVE until validated on more models.
 */
object ColorCost {
    /** The filament state of a triangle's paint, 0 (unpainted) mapped to [own]. */
    fun effectiveStates(code: String?, own: Int): Map<Int, Double> {
        if (code == null) return mapOf(own to 1.0)
        val out = HashMap<Int, Double>()
        fun walk(n: Paint.Node, w: Double) {
            when (n) {
                is Paint.Node.Leaf -> out.merge(if (n.state == 0) own else n.state, w, Double::plus)
                is Paint.Node.Split -> n.children.forEach { walk(it, w / n.children.size) } // equal share: sub-triangle geometry isn't rebuilt
            }
        }
        walk(Paint.decode(code), 1.0)
        return out
    }

    /** The state covering most of the triangle (ties: lowest state). */
    fun dominantState(code: String?, own: Int): Int =
        effectiveStates(code, own).entries.sortedWith(compareByDescending<Map.Entry<Int, Double>> { it.value }.thenBy { it.key }).first().key

    /**
     * The set of filament states present in each layer, as bitmasks (state s -> bit s-1; states above 31 share bit 30).
     * [layerHeight] mm; layers start at the mesh's lowest vertex. A triangle contributes to every layer whose mid-plane its z-range spans,
     * each state it covers by at least [minShare] of its area.
     */
    fun layerMasks(mesh: Mesh, own: Int, layerHeight: Double = 0.2, minShare: Double = 0.1): IntArray {
        val v = mesh.vertices; val t = mesh.triangles
        if (t.isEmpty()) return IntArray(0)
        var zMin = Float.MAX_VALUE; var zMax = -Float.MAX_VALUE
        for (i in 2 until v.size step 3) { if (v[i] < zMin) zMin = v[i]; if (v[i] > zMax) zMax = v[i] }
        val layers = maxOf(1, Math.ceil((zMax - zMin) / layerHeight - 1e-6).toInt())
        val masks = IntArray(layers)
        val cache = HashMap<String, Int>()
        for (tri in 0 until t.size / 3) {
            val z0 = v[t[tri * 3] * 3 + 2]; val z1 = v[t[tri * 3 + 1] * 3 + 2]; val z2 = v[t[tri * 3 + 2] * 3 + 2]
            val lo = minOf(z0, z1, z2); val hi = maxOf(z0, z1, z2)
            // Slicers cut each layer at its mid-plane, so a triangle shows in layer l only if its z-range spans zMin + (l + 0.5) * h.
            // Flat (top/bottom) triangles never span one; they go to the layer they sit in.
            val a: Int; val b: Int
            if (hi - lo < 1e-4f) { a = ((lo - zMin) / layerHeight - 1e-6).toInt().coerceIn(0, layers - 1); b = a }
            else {
                a = Math.ceil((lo - zMin) / layerHeight - 0.5).toInt().coerceAtLeast(0)
                b = Math.floor((hi - zMin) / layerHeight - 0.5).toInt().coerceAtMost(layers - 1)
                if (a > b) continue
            }
            val code = mesh.paint?.getOrNull(tri)
            val mask = if (code == null) bit(own) else cache.getOrPut(code) {
                effectiveStates(code, own).filterValues { it >= minShare }.keys.fold(0) { m, s -> m or bit(s) }
            }
            for (l in a..b) masks[l] = masks[l] or mask
        }
        return masks
    }

    private fun bit(state: Int) = 1 shl (minOf(state, 31) - 1)

    /**
     * Estimated filament changes: within each layer one change per extra colour, plus one between layers whose colour sets
     * share nothing (slicers order each layer to start with the colour the previous one ended on).
     */
    fun estimateChanges(masks: IntArray): Int {
        var changes = 0
        for (l in masks.indices) {
            val k = Integer.bitCount(masks[l])
            if (k > 1) changes += k - 1
            if (l > 0 && masks[l] != 0 && masks[l - 1] != 0 && masks[l] and masks[l - 1] == 0) changes += 1
        }
        return changes
    }

    fun estimateChanges(mesh: Mesh, own: Int, layerHeight: Double = 0.2) = estimateChanges(layerMasks(mesh, own, layerHeight))
}

/**
 * How a multicolour system turns filament changes into waste: flush per change, plus the prime tower, which costs a fixed amount
 * per layer it is built on and a further amount per change. [towerScale] scales the AFC-calibrated tower terms to other systems.
 *
 * Calibration (all PLA, 0.4 mm, 0.2 mm layers, Orca-family slicers): the AFC tower terms are an exact two-point fit through the
 * E7 robot (375 layers, 522 changes, tower 33.97 g) and the 2026-10-07 COSMOS dry-run block (120 layers, 3 changes, tower 2.23 g);
 * flush per change is measured on both (0.323 and 0.303 g). With two points and two parameters there is no held-out check yet, and
 * the AMS and toolchanger rows only rescale the AFC shape to one measured total each: SPECULATIVE until more slices are compared.
 */
enum class PurgeModel(val label: String, val flushPerChangeG: Double, val towerScale: Double, val source: String) {
    SINGLE_NOZZLE_AFC("Single-nozzle changer (AFC)", 0.323, 1.0, "E7 Orca 2.4.2 on COSMOS AFC (522 changes) + dry-run block (3 changes)"),
    SINGLE_NOZZLE_AMS("Single-nozzle changer (AMS)", 0.359, 0.885, "E7 Bambu Studio X1C (521 changes: flushed 186.97 g, tower 30.05 g)"),
    /** Toolchanger: no flushing, the tower alone purges. */
    TOOLCHANGER("Toolchanger (U1)", 0.0, 1.366, "E7 Snapmaker Orca on U1 (539 changes, tower 47.66 g)");

    fun towerG(changes: Int, layers: Int) = towerScale * (TOWER_PER_LAYER_G * layers + TOWER_PER_CHANGE_G * changes)
    fun wasteGrams(changes: Int, layers: Int) = flushPerChangeG * changes + towerG(changes, layers)

    companion object {
        const val TOWER_PER_LAYER_G = 0.01727
        const val TOWER_PER_CHANGE_G = 0.0527
    }
}
