package com.nozzleitall.project

import java.io.File
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Stage 4 calibration probe: estimated filament changes vs the E7 measured counts. Skipped without E7_DIR. */
class ColorCostProbeTest {
    @Test fun calibrate() {
        val dir = System.getenv("E7_DIR"); assumeTrue(dir != null)
        // measured in E7: cartoon 522 (AFC) / 521 (X1C) / 539 (U1); realistic 558 (AFC) / 564 (U1); split 946 (AFC) / 1621 (U1, 6 slots)
        for (name in listOf("05_mc_cartoon", "06_mc_realistic", "07_split")) {
            val p = ThreeMf.read(File(dir, "$name.3mf")); val o = p.objects[0]
            val t0 = System.nanoTime()
            val masks = ColorCost.layerMasks(o.mesh, o.filament ?: 1)
            val est = ColorCost.estimateChanges(masks)
            val ms = (System.nanoTime() - t0) / 1_000_000
            val perK = masks.groupBy { Integer.bitCount(it) }.mapValues { it.value.size }.toSortedMap()
            println("CC $name: layers=${masks.size} estChanges=$est colours/layer=$perK ${ms}ms wasteAFC=%.0fg wasteU1=%.0fg".format(PurgeModel.SINGLE_NOZZLE_AFC.wasteGrams(est, masks.size), PurgeModel.TOOLCHANGER.wasteGrams(est, masks.size)))
        }
    }
}

class ColorSimplifyProbeTest {
    @Test fun sweep() {
        val dir = System.getenv("E7_DIR"); assumeTrue(dir != null)
        for (name in listOf("05_mc_cartoon", "06_mc_realistic")) {
            val p = ThreeMf.read(File(dir, "$name.3mf")); val o = p.objects[0]; val own = o.filament ?: 1
            val before = ColorCost.estimateChanges(o.mesh, own)
            println("CS $name baseline estChanges=$before")
            for (a in listOf(0.5, 1.0, 2.0, 4.0, 8.0, 16.0)) {
                val t0 = System.nanoTime()
                val r = ColorSimplify.simplify(o.mesh, own, a)
                val ms = (System.nanoTime() - t0) / 1_000_000
                val after = ColorCost.estimateChanges(r.mesh, own)
                println("CS $name minArea=$a regions ${r.regionsBefore}->${r.regionsAfter} estChanges $before->$after (${100 * (before - after) / before}%% fewer) repainted=${r.trianglesRepainted} changedArea=%.2f%% wasteAFC %.0f->%.0fg ${ms}ms"
                    .format(100 * r.changedAreaFraction, PurgeModel.SINGLE_NOZZLE_AFC.wasteGrams(before, 375), PurgeModel.SINGLE_NOZZLE_AFC.wasteGrams(after, 375)))
            }
        }
    }
}

class ColorSimplifyExportTest {
    /** Writes simplified SLICER_HANDOFF variants of the E7 painted files to E7_OUT (skipped when unset). */
    @Test fun export() {
        val dir = System.getenv("E7_DIR"); val out = System.getenv("E7_OUT"); assumeTrue(dir != null && out != null)
        File(out).mkdirs()
        for (name in listOf("05_mc_cartoon", "06_mc_realistic")) {
            val p = ThreeMf.read(File(dir, "$name.3mf")); val o = p.objects[0]; val own = o.filament ?: 1
            for (a in listOf(4.0, 16.0, 32.0)) {
                val r = ColorSimplify.simplify(o.mesh, own, a)
                val q = p.copy(objects = listOf(o.copy(mesh = r.mesh)))
                File(out, "${name}__simp${a.toInt()}.3mf").writeBytes(ThreeMf.write(q, ExportOptions.SLICER_HANDOFF))
                println("CSX $name simp${a.toInt()} estChanges=${ColorCost.estimateChanges(r.mesh, own)} changedArea=%.2f%% size=${File(out, "${name}__simp${a.toInt()}.3mf").length()}".format(100 * r.changedAreaFraction))
            }
        }
    }
}
