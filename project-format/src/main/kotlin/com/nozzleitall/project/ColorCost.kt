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

/** How a multicolour system turns filament changes into waste. [gramsPerChange] covers flush + prime tower for a typical 0.4 mm PLA colour pair. */
enum class PurgeModel(val label: String, val gramsPerChange: Double, val source: String) {
    /** E7: Elegoo COSMOS AFC / Orca 2.4.2, 522 changes: flushed 168.71 g + tower 33.97 g. */
    SINGLE_NOZZLE_AFC("Single-nozzle changer (AFC)", 0.388, "E7 Orca 2.4.2 on COSMOS AFC (522 changes, 202.7 g waste)"),
    /** E7: Bambu X1C-style AMS / Bambu Studio, 521 changes: flushed 186.97 g + tower 30.05 g. */
    SINGLE_NOZZLE_AMS("Single-nozzle changer (AMS)", 0.417, "E7 Bambu Studio X1C (521 changes, 217.0 g waste)"),
    /** E7: Snapmaker U1 / Snapmaker Orca, 539 changes: tower 47.66 g only (toolchanger, no flushing). */
    TOOLCHANGER("Toolchanger (U1)", 0.088, "E7 Snapmaker Orca on U1 (539 changes, 47.7 g tower)");

    fun wasteGrams(changes: Int) = changes * gramsPerChange
}
