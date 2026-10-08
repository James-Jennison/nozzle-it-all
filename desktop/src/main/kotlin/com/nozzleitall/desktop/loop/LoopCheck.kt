package com.nozzleitall.desktop.loop

import com.nozzleitall.desktop.prepare.PrepItem
import com.nozzleitall.project.ProjectManifest
import net.jamesjennison.klippercompanion.BindingResult
import net.jamesjennison.klippercompanion.FilamentSlot
import net.jamesjennison.klippercompanion.InventorySpool
import net.jamesjennison.klippercompanion.PaletteEntry
import net.jamesjennison.klippercompanion.PaletteIssue
import net.jamesjennison.klippercompanion.PaletteValidation
import net.jamesjennison.klippercompanion.SpoolBinding

/**
 * ForgeMatter phase 2: the "is this plate going to print the colours I think, from spools I own, on what is loaded?" check that sits
 * between slicing and sending. Pure rules over what the Prepare screen already has; no I/O and no UI, so it is testable headless.
 *
 * Slots are the printer's materials (`PrepareState.materials()`: loaded toolheads when the printer reports them). A painted model's
 * file filament N prints in slot [PrepItem.slotFor] N; with a 3MF exported by `ExportOptions.SLICER_HANDOFF` the design colours are
 * not in the file, so a colour check only happens where the source file carried them.
 */
object LoopCheck {
    data class Result(
        val slots: List<FilamentSlot>,
        val palette: List<PaletteEntry>,
        val binding: BindingResult,
        val issues: List<PaletteIssue>,
    ) {
        val canSend: Boolean get() = PaletteValidation.canPrint(issues)
    }

    /** The printer's materials as binding slots; tool = slot - 1 (the sliced file's T number). Slots with no type are empty. */
    fun slotsOf(materials: List<ProjectManifest.MaterialSlot>): List<FilamentSlot> =
        materials.sortedBy { it.slot }.map { m ->
            FilamentSlot(tool = m.slot - 1, material = m.type?.uppercase()?.takeIf { it.isNotBlank() }, colorHex = m.colorHex?.takeIf { it.isNotBlank() }?.let(::normalise),
                vendor = m.vendor?.takeIf { it.isNotBlank() })
        }

    /**
     * What the plate asks of each slot: every filament its models use (painted states and the unpainted default), mapped to the
     * slot it prints in. [gramsPerTool] is the slicer's per-filament weight from the G-code header (null before slicing).
     */
    fun paletteOf(items: List<PrepItem>, gramsPerTool: List<Double>? = null): List<PaletteEntry> {
        val byTool = LinkedHashMap<Int, PaletteEntry>()
        fun add(tool: Int, colour: String?, type: String?) {
            if (tool < 0) return
            val prev = byTool[tool]
            byTool[tool] = PaletteEntry(tool, prev?.colorHex ?: colour?.let(::normalise), prev?.material ?: type?.uppercase()?.takeIf { it.isNotBlank() },
                gramsPerTool?.getOrNull(tool))
        }
        for (item in items) {
            // The unpainted default prints in the object's own slot, with the file's own filament as its design colour when it said.
            add(item.slot - 1, item.ownFilament?.let { item.sources.getOrNull(it - 1)?.colorHex }, item.ownFilament?.let { item.sources.getOrNull(it - 1)?.type })
            for (n in item.painted) add(item.slotFor(n) - 1, item.sources.getOrNull(n - 1)?.colorHex, item.sources.getOrNull(n - 1)?.type)
        }
        return byTool.values.sortedBy { it.tool }
    }

    fun check(
        items: List<PrepItem>,
        materials: List<ProjectManifest.MaterialSlot>,
        inventory: List<InventorySpool>,
        manual: Map<Int, String> = emptyMap(),
        slotTagUids: Map<Int, String> = emptyMap(),
        gramsPerTool: List<Double>? = null,
    ): Result {
        val slots = slotsOf(materials)
        val palette = paletteOf(items, gramsPerTool)
        val binding = SpoolBinding.bind(slots, inventory, manual, slotTagUids)
        return Result(slots, palette, binding, PaletteValidation.validate(palette, slots, binding))
    }

    private fun normalise(hex: String): String {
        val s = hex.trim().removePrefix("#")
        return if (s.length >= 6) "#" + s.substring(0, 6).uppercase() else hex
    }
}
