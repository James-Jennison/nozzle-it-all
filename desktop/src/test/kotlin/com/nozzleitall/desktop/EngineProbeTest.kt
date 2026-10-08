package com.nozzleitall.desktop

import com.nozzleitall.desktop.prepare.*
import com.nozzleitall.project.*
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

/**
 * ForgeMatter phase 2 probe: slice a painted 3MF with NIA's own desktop engine and report what it says, so the engine's numbers can be
 * compared with Orca's. Skipped unless PROBE_3MF is set. PROBE_PROFILE (default elegoo_centauri_carbon_canvas), PROBE_COLOURS (comma list).
 */
class EngineProbeTest {
    @Test fun slice() {
        val path = System.getenv("PROBE_3MF"); assumeTrue(path != null)
        val bin = SliceEngine.locateEngine(); assumeTrue("slicing engine available", bin != null)
        val profileId = System.getenv("PROBE_PROFILE") ?: "elegoo_centauri_carbon_canvas"
        val colours = (System.getenv("PROBE_COLOURS") ?: "#F5BEC5,#FFFFFF,#212121,#929292").split(",")
        val prof = ProfileCatalog.byId(profileId) ?: error("no profile $profileId; have ${ProfileCatalog.all.map { it.id }}")
        val tmp = Files.createTempDirectory("probe").toFile()
        val src = ThreeMf.read(File(path)); val o = src.objects[0]
        val b = o.mesh.bounds()
        val obj = ModelObject(1, o.name, o.mesh, Transform.translate(prof.bedW / 2.0 - (b[3] - b[0]) / 2.0, prof.bedD / 2.0 - (b[4] - b[1]) / 2.0, 0.0), o.filament)
        val producer = ProjectManifest.Producer("t", "desktop", "t")
        val m = ProjectManifest("p", 1, "n", producer, producer, 1, ProjectManifest.PrinterTarget(prof.model, profileId = prof.id),
            listOf(ProjectManifest.PlateEntry(1, "Plate 1", listOf(ProjectManifest.ObjectEntry(1, o.name, 1, paintSlots = colours.indices.map { it + 1 })))))
        val slots = colours.mapIndexed { i, c -> ProjectManifest.MaterialSlot(i + 1, "PLA", colorHex = c) }
        val t0 = System.nanoTime()
        val out = SliceEngine(bin!!, File(tmp, "slices").apply { mkdirs() }).slice(
            SliceRequest(Project3mf(listOf(obj), emptyMap(), m), ProfileCatalog.materialize(File(tmp, "cache"), prof.id), QualityPreset.STANDARD, false, 15, slots)) { _, _ -> }
        val ms = (System.nanoTime() - t0) / 1_000_000
        println("EP profile=${prof.id} bed=${prof.bedW}x${prof.bedD} ${ms}ms outcome=${out::class.simpleName}")
        when (out) {
            is SliceOutcome.Done -> {
                val s = out.stats
                println("EP layers=${s.layers} seconds=${s.seconds} grams=${s.grams} metres=${s.metres} toolChanges=${s.toolChanges} warnings=${out.warnings}")
                val keep = Regex("^;\\s*(filament used \\[(mm|g|cm3)\\]|total filament used \\[g\\]|total filament change|total layers count|estimated printing time|filament_colour|filament_type|nozzle_temperature =|enable_prime_tower|wipe_tower_[xy]|printer_settings_id|print_settings_id)")
                out.gcode.useLines { ls -> ls.filter { keep.containsMatchIn(it) }.forEach { println("EP   $it") } }
                val tcalls = out.gcode.readLines().filter { Regex("^T\\d+").containsMatchIn(it) }
                println("EP   T commands: ${tcalls.take(12)} (${tcalls.size})")
                File(System.getenv("PROBE_OUT") ?: tmp.path).mkdirs()
                out.gcode.copyTo(File(System.getenv("PROBE_OUT") ?: tmp.path, "probe_$profileId.gcode"), overwrite = true)
            }
            is SliceOutcome.Failed -> println("EP FAILED ${out.message}\n${out.log.takeLast(1500)}")
            else -> {}
        }
    }
}


/**
 * Batch version for estimator validation: slices every .3mf in PROBE_DIR with the desktop engine and prints one CSV row per file next to
 * ColorCost's estimate. PROBE_COLOURS gives the palette for files that carry none; files with more colours than the profile has slots are skipped.
 */
class EngineBatchProbeTest {
    @Test fun batch() {
        val dir = System.getenv("PROBE_DIR"); assumeTrue(dir != null)
        val bin = SliceEngine.locateEngine(); assumeTrue("slicing engine available", bin != null)
        val profileId = System.getenv("PROBE_PROFILE") ?: "elegoo_centauri_carbon_canvas"
        val dflt = (System.getenv("PROBE_COLOURS") ?: "#F5BEC5,#FFFFFF,#212121,#929292").split(",")
        val prof = ProfileCatalog.byId(profileId)!!
        println("EB file,triangles,usedStates,layersEst,changesEst,layersEngine,changesEngine,gramsEngine,secondsEngine,sliceMs")
        for (f in File(dir).walkTopDown().filter { it.isFile && it.name.endsWith(".3mf") }.sortedBy { it.path }) {
            val tmp = Files.createTempDirectory("batch").toFile()
            try {
                val src = ThreeMf.read(f); val o = src.objects[0]; val own = o.filament ?: 1
                val used = (o.mesh.paint?.filterNotNull()?.flatMap { ColorCost.effectiveStates(it, own).keys }?.toSet() ?: emptySet()) + own
                val colours = src.filaments.mapNotNull { it.colorHex }.takeIf { it.size >= used.max() } ?: dflt
                if (used.max() > 4 || colours.size > 4) { println("EB ${f.name},${o.mesh.triangles.size / 3},${used.sorted()},SKIPPED (more than 4 colours)"); continue }
                val masks = ColorCost.layerMasks(o.mesh, own)
                val b = o.mesh.bounds()
                val obj = ModelObject(1, o.name, o.mesh, Transform.translate(prof.bedW / 2.0 - (b[3] - b[0]) / 2.0, prof.bedD / 2.0 - (b[4] - b[1]) / 2.0, 0.0), o.filament)
                val producer = ProjectManifest.Producer("t", "desktop", "t")
                val n = colours.size
                val m = ProjectManifest("p", 1, "n", producer, producer, 1, ProjectManifest.PrinterTarget(prof.model, profileId = prof.id),
                    listOf(ProjectManifest.PlateEntry(1, "Plate 1", listOf(ProjectManifest.ObjectEntry(1, o.name, 1, paintSlots = (1..n).toList())))))
                val slots = colours.take(n).mapIndexed { i, c -> ProjectManifest.MaterialSlot(i + 1, "PLA", colorHex = c) }
                val t0 = System.nanoTime()
                val out = SliceEngine(bin!!, File(tmp, "slices").apply { mkdirs() }).slice(
                    SliceRequest(Project3mf(listOf(obj), emptyMap(), m), ProfileCatalog.materialize(File(tmp, "cache"), prof.id), QualityPreset.STANDARD, false, 15, slots)) { _, _ -> }
                val ms = (System.nanoTime() - t0) / 1_000_000
                when (out) {
                    is SliceOutcome.Done -> println("EB ${f.name},${o.mesh.triangles.size / 3},${used.sorted()},${masks.size},${ColorCost.estimateChanges(masks)},${out.stats.layers},${out.stats.toolChanges},${out.stats.grams},${out.stats.seconds},$ms")
                    is SliceOutcome.Failed -> println("EB ${f.name},${o.mesh.triangles.size / 3},${used.sorted()},FAILED ${out.message.take(120)}")
                    else -> println("EB ${f.name},cancelled")
                }
            } catch (e: Throwable) { println("EB ${f.name},ERROR ${e::class.simpleName} ${e.message?.take(120)}") } finally { tmp.deleteRecursively() }
        }
    }
}
