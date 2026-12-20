@file:OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
package com.nozzleitall.desktop.prepare

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.ui.input.pointer.*
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.input.key.*
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toComposeImageBitmap
import com.nozzleitall.design.NozzleTokens
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp
import com.nozzleitall.desktop.AppState
import com.nozzleitall.desktop.Destination
import com.nozzleitall.desktop.screens.*
import com.nozzleitall.desktop.ui.*
import com.nozzleitall.printer.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.awt.FileDialog
import java.awt.Frame
import java.io.File
import java.security.MessageDigest

internal data class PreparedSendIdentity(val printerId: String, val preparedDigest: String?,
                                         val projectId: String?, val projectRevision: Long?, val plateId: String?,
                                         val targetProfileId: String?, val inputDigest: String?, val engineBuild: String?,
                                         val draftPlateId: String? = null)

internal fun isSameQueuedPrint(item: com.nozzleitall.desktop.queue.QueueItem, request: PreparedSendIdentity): Boolean {
    if (request.preparedDigest == null || item.sha256 != request.preparedDigest ||
        item.printerId != request.printerId || item.targetProfileId != request.targetProfileId) return false
    return if (request.projectId != null && request.projectRevision != null && request.plateId != null) {
        item.projectId == request.projectId && item.projectRevision == request.projectRevision && item.plateId == request.plateId
    } else {
        request.projectId == null && request.projectRevision == null && request.plateId == null &&
            item.projectId == null && item.projectRevision == null && item.plateId == null &&
            request.inputDigest != null && item.inputDigest == request.inputDigest &&
            request.engineBuild != null && item.engineBuild == request.engineBuild &&
            request.draftPlateId != null && item.draftPlateId == request.draftPlateId
    }
}

private fun digestPreparedFile(file: File): String {
    val md = MessageDigest.getInstance("SHA-256")
    file.inputStream().use { input -> val buffer = ByteArray(8192); while (true) {
        val count = input.read(buffer)
        if (count < 0) break
        md.update(buffer, 0, count)
    } }
    return md.digest().joinToString("") { "%02x".format(it) }
}

internal fun writePresetComparison(changes: List<String>, target: File) {
    check(!target.exists()) { "The selected comparison file already exists. Choose a new name." }
    val temporary = File(target.parentFile, ".${target.name}.${java.util.UUID.randomUUID()}.part")
    try {
        temporary.outputStream().use { output ->
            output.write(changes.joinToString("\n", postfix = "\n").toByteArray(Charsets.UTF_8))
            output.flush()
            output.fd.sync()
        }
        java.nio.file.Files.createLink(target.toPath(), temporary.toPath())
    } finally { temporary.delete() }
}

@Composable
private fun profileValuesFor(p: PrepareState): Result<com.nozzleitall.desktop.settings.ProfileValues>? {
    val selection = p.presetSelection()
    return key(selection) {
        val loaded by produceState<Result<com.nozzleitall.desktop.settings.ProfileValues>?>(null) {
            value = withContext(Dispatchers.IO) { runCatching {
                com.nozzleitall.desktop.settings.ProfileValues.read(p.profileDir(selection),
                    com.nozzleitall.desktop.settings.SettingsCatalog.bundled)
            } }
        }
        loaded
    }
}

fun chooseFiles(title: String, extensions: List<String>, multiple: Boolean = true): List<File> {
    val d = FileDialog(null as Frame?, title, FileDialog.LOAD)
    d.isMultipleMode = multiple
    d.setFilenameFilter { _, n -> extensions.any { n.endsWith(".$it", true) } }
    d.isVisible = true
    return d.files?.toList() ?: emptyList()
}

fun chooseSaveFile(title: String, suggested: String): File? {
    val d = FileDialog(null as Frame?, title, FileDialog.SAVE); d.file = suggested; d.isVisible = true
    return d.file?.let { File(d.directory, it) }
}

private enum class Drawer { PRINTER, FILAMENT, PROCESS, SEND, CUT, AI }

/**
 * The Workspace: one place from model to print. A bar across the top holds the project, the printer, filaments and print profile
 * (each opens its settings in a drawer) and the Slice / Send step; the objects are listed on the left and the plate takes the rest.
 */
@Composable
fun PrepareScreen(state: AppState) {
    val p = state.prepare
    val c = Nz.colors
    val camera = p.camera
    val focus = androidx.compose.ui.platform.LocalFocusManager.current
    var drawer by remember { mutableStateOf<Drawer?>(null) }
    var compactObjectsOpen by remember { mutableStateOf(false) }
    fun toggle(d: Drawer) { drawer = if (drawer == d) null else d }
    val done = p.slice as? SliceState.Done
    // The tools need an object; settings pages from the printer and filament icons open the print settings drawer.
    LaunchedEffect(p.selectedIds) { if (p.selectedIds.size != 1 && (drawer == Drawer.CUT || drawer == Drawer.AI)) drawer = null }
    LaunchedEffect(drawer, p.selected) { if (drawer != Drawer.AI || (p.aiItemId != null && p.aiItemId != p.selected)) p.aiDiscard() }
    LaunchedEffect(p.settingsScope) { if (p.settingsScope != com.nozzleitall.desktop.settings.Scope.PROCESS) drawer = Drawer.PROCESS }
    LaunchedEffect(state.requestedJobStage) {
        when (state.requestedJobStage) {
            JobStage.PREPARE -> { p.showPreview = false; drawer = null }
            JobStage.SLICE -> { p.showPreview = p.slice is SliceState.Done; drawer = null }
            JobStage.SEND -> if (p.slice is SliceState.Done) drawer = Drawer.SEND
            else -> Unit
        }
        state.requestedJobStage = null
    }
    // PrepareState shows the preview when slicing finishes. Keep the chosen stage when returning from Monitor.
    LaunchedEffect(done) { if (done == null && drawer == Drawer.SEND) { drawer = null; p.showPreview = false } }
    BoxWithConstraints(Modifier.fillMaxSize()) {
    val compactWorkspace = maxWidth < 900.dp
    Column(Modifier.fillMaxSize()) {
        JobStageBar(
            current = when { drawer == Drawer.SEND -> JobStage.SEND; p.showPreview -> JobStage.SLICE; else -> JobStage.PREPARE },
            canSlice = p.plateItems().isNotEmpty(), canSend = done != null, canMonitor = p.printer() != null,
            onPrepare = { p.showPreview = false; drawer = null },
            onSlice = { if (done != null) { p.showPreview = true; drawer = null } else p.slice(state.scope) },
            onSend = { drawer = Drawer.SEND },
            onMonitor = { p.printer()?.let { state.openPrinter(it.config.identity.id) } })
        WorkspaceBar(state, drawer, ::toggle)
        Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (!compactWorkspace) Spacer(Modifier.width(312.dp))
            else NzButton("Objects (${p.plateItems().size})", { compactObjectsOpen = !compactObjectsOpen },
                kind = if (compactObjectsOpen) ButtonKind.PRIMARY else ButtonKind.SECONDARY, testTag = "compact-objects")
            Box(Modifier.weight(1f)) { PlateTabs(p) }
            if (p.plateNames.size > 1) NzButton("Plate overview", { p.showPlateOverview = true }, kind = ButtonKind.QUIET,
                testTag = "plate-overview")
        }
        if (compactWorkspace) {
            val alertScroll = rememberScrollState()
            if (alertScroll.maxValue > 0)
                Txt("Alerts · scroll to read all", Nz.type.bodySmall, c.textMuted,
                    modifier = Modifier.padding(horizontal = 12.dp))
            Column(Modifier.fillMaxWidth().heightIn(max = 100.dp)
                .onKeyEvent { event ->
                    if (event.type != KeyEventType.KeyDown) return@onKeyEvent false
                    val delta = when (event.key) {
                        Key.DirectionDown -> 48f
                        Key.DirectionUp -> -48f
                        Key.PageDown -> 100f
                        Key.PageUp -> -100f
                        else -> return@onKeyEvent false
                    }
                    alertScroll.dispatchRawDelta(delta)
                    true
                }
                .focusable()
                .verticalScroll(alertScroll)) {
                (p.slice as? SliceState.Failed)?.let { Banner(it.message, BannerKind.DANGER) }
                p.notice?.let { Banner(it, BannerKind.WARNING, "Dismiss" to { p.notice = null }) }
            }
        }
        Row(Modifier.fillMaxWidth().weight(1f).padding(start = 12.dp, end = 12.dp, bottom = 12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        // Left: the objects on this plate, and the selected one's settings.
        if (!compactWorkspace) Column(Modifier.width(300.dp).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            p.notice?.let { Banner(it, BannerKind.WARNING, "Dismiss" to { p.notice = null }) }
            (p.slice as? SliceState.Failed)?.let { Banner(it.message, BannerKind.DANGER) }
            Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (Nz.textScale >= 1.5f && !p.showPreview && drawer != Drawer.AI)
                    AdviceStrip(state, onChoosePrinter = { drawer = Drawer.PRINTER })
                StepObjects(state)
            }
        }
        // Right: the plate fills the space. Its controls float over it, so nothing pushes the model smaller.
        val onPlate = p.plateItems()
        val sel = onPlate.firstOrNull { it.id == p.selected }
        val slots = p.materials()
        val slotColors = slots.map { parseHex(it.colorHex) ?: c.accent }
        val objects = onPlate.map { item ->
            val aiMesh = p.aiPreviewMesh?.takeIf { drawer == Drawer.AI && item.id == p.aiItemId && !p.aiShowOriginal }
            // A slot is a loaded filament or a Full Spectrum mix (drawn in its blended colour).
            // While a non-colour paint tool is open on the selected object, that kind of paint is what the plate shows.
            val shown = p.paintKind?.takeIf { item.id == p.selected && it != PaintOps.Kind.COLOUR }
            val paintColors = when (shown) {
                PaintOps.Kind.SUPPORT -> listOf(null, Color(0xFF3BA55D), Color(0xFFE5484D))
                PaintOps.Kind.SEAM -> listOf(null, Color(0xFF3E7BFA), Color(0xFFF5A623))
                PaintOps.Kind.FUZZY -> listOf(null, Color(0xFF9B59B6))
                else -> if (aiMesh != null) List(maxOf(p.aiPrepared?.filaments?.maxOfOrNull { it.index } ?: 0, item.paintSlots.maxOrNull() ?: 0, item.slot).coerceIn(0, 255) + 1) { n -> parseHex(p.slotHex(if (n == 0) item.slot else n)) }
                    else if (item.painted.isEmpty()) emptyList() else List((item.painted.maxOrNull() ?: 0) + 1) { n -> parseHex(p.slotHex(item.slotFor(n))) }
            }
            PlateObject(item.id, item.name, aiMesh ?: item.mesh, parseHex(p.slotHex(item.slot)) ?: c.accent, item.x, item.y, item.rotZ, item.scale, item.id in p.selectedIds, paintColors,
                when (shown) { PaintOps.Kind.SUPPORT -> 1; PaintOps.Kind.SEAM -> 2; PaintOps.Kind.FUZZY -> 3; else -> 0 },
                item.sx, item.sy, item.sz, item.parts.toList(), reach = item.reach, height = item.height)
        }
        val (bw, bd) = p.bed
        // Zoom to fit the bed when the printer (and so the bed) changes.
        LaunchedEffect(bw, bd) { camera.fitBed(bw, bd) }
        val shape = RoundedCornerShape(20.dp)
        BoxWithConstraints(Modifier.weight(1f).fillMaxHeight().clip(shape).background(c.surfaceSunken).border(1.dp, c.line, shape)) {
            val viewportWidth = maxWidth
            if (onPlate.isEmpty() && !p.showPreview) EmptyState(NzIcon.IMPORT, if (p.items.isEmpty()) "Start with a model" else "${p.plateNames.getOrNull(p.currentPlate) ?: "This plate"} is empty",
                "Add an STL, 3MF or OBJ file, or open a saved project. Nothing leaves this computer.", Modifier.align(Alignment.Center)) {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NzButton("Add model", { chooseFiles("Add a model", listOf("stl", "3mf", "obj")).forEach { f -> runCatching { p.importModel(f) }.onFailure { p.notice = it.message } } }, kind = ButtonKind.PRIMARY, icon = NzIcon.IMPORT)
                    NzButton("Open a project", { state.destination = Destination.PROJECTS }, kind = ButtonKind.SECONDARY, icon = NzIcon.PROJECTS)
                    if (state.fleet.order.value.isEmpty()) NzButton("Find my printer", { state.findPrinterRequested = true; state.destination = Destination.FLEET }, kind = ButtonKind.SECONDARY, icon = NzIcon.SEARCH, testTag = "workspace-find-printer")
                }
            }
            else PlateViewer(bw, bd, objects, camera, c.surfaceRaised, c.lineStrong, Modifier.fillMaxSize(),
                preview = if (p.showPreview) done?.preview else null, previewLayer = p.previewLayer, toolColors = slotColors,
                previewView = p.previewView ?: if ((done?.preview?.toolsUsed?.size ?: 0) > 1) PreviewView.TOOL else PreviewView.LINE_TYPE,
                paint = p.selected?.takeIf { p.paintKind != null && !p.showPreview }?.let { id -> PaintInput(id, p.paintRadius) { rays -> p.paintStroke(id, rays) } },
                onSelection = { id, ctrl, shift -> focus.clearFocus(); p.selectObject(id, ctrl, shift) }, accent = c.accent,
                onMove = p::moveSelection, onTurn = p::turnSelection, onResize = p::resizeSelection,
                onTransformStart = p::beginSelectionTransform, onTransformEnd = p::endSelectionTransform, backgroundColor = c.surfaceSunken)
            if (compactWorkspace && onPlate.isEmpty() && !p.showPreview) Box(Modifier.align(Alignment.TopStart).padding(12.dp)) {
                TooltipArea(tooltip = { Card { Txt("Drag to orbit · Shift-drag to pan · Scroll to zoom", Nz.type.bodySmall) } }) {
                    NzButton("Reset view", { camera.reset() }, Modifier.semantics {
                        contentDescription = "Reset view. Drag to orbit, Shift-drag to pan, scroll to zoom."
                    }, kind = ButtonKind.QUIET, testTag = "plate-reset-view")
                }
            }
            // Top left: the plate tools.
            if (!p.showPreview && onPlate.isNotEmpty()) Column(Modifier.align(Alignment.TopStart).padding(12.dp)) {
                val toolWidth = if (Nz.textScale >= 1.5f && viewportWidth >= 530.dp)
                    viewportWidth - 344.dp else viewportWidth - 24.dp
                Floating(Modifier.widthIn(max = toolWidth).horizontalScroll(rememberScrollState())) {
                    PlateToolbar(p, sel, drawer) { toggle(it) }
                }
            }
            if (p.showPreview && done?.preview != null) Column(Modifier.align(Alignment.TopStart).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                PreviewLegend(p, done.preview, p.previewView ?: if (done.preview.toolsUsed.size > 1) PreviewView.TOOL else PreviewView.LINE_TYPE, slots)
                if (done.preview.truncated) Banner(
                    "Preview limited to ${GcodePreview.MAX_SEGMENTS} extrusion paths; the sliced file may have more.",
                    BannerKind.WARNING,
                    modifier = Modifier.widthIn(max = if (viewportWidth < 900.dp) 260.dp else 380.dp)
                )
            }
            if (p.showPreview && done != null && done.preview == null) Box(Modifier.align(Alignment.TopStart).padding(12.dp)) {
                Banner("The sliced file has no available toolpath preview. Return to Plate or slice again before reviewing it.", BannerKind.WARNING)
            }
            // Top right: the drawer: print setup, the Send step, or the panel for the tool in use (paint, cut, AI auto-paint).
            val toolOpen = !p.showPreview && sel != null && (p.paintKind != null || drawer == Drawer.CUT || drawer == Drawer.AI)
            val settingsOpen = drawer == Drawer.PRINTER || drawer == Drawer.FILAMENT || drawer == Drawer.PROCESS || (drawer == Drawer.SEND && done != null)
            if (!toolOpen && !settingsOpen) {
                val compactContext = maxWidth < 900.dp
                var contextExpanded by remember { mutableStateOf(false) }
                val printer = p.printer()
                val environment by state.environment.view.collectAsState()
                Column(Modifier.align(Alignment.TopEnd)
                    .padding(top = if (compactContext && !p.showPreview && onPlate.isNotEmpty() &&
                        (Nz.textScale < 1.5f || viewportWidth < 530.dp)) 70.dp else 12.dp,
                        end = 12.dp, bottom = 12.dp)
                    .width(if (compactContext && Nz.textScale >= 1.5f) 320.dp else if (compactContext) 260.dp else 290.dp)
                    .heightIn(max = maxHeight - 24.dp).verticalScroll(rememberScrollState())
                    .clip(RoundedCornerShape(14.dp)).background(c.surface.copy(alpha = 0.97f))
                    .border(1.dp, c.line, RoundedCornerShape(14.dp)).padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(7.dp)) {
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Txt("Job context", Nz.type.label, modifier = Modifier.weight(1f))
                        if (compactContext) NzButton(if (contextExpanded) "Collapse" else "Expand", { contextExpanded = !contextExpanded },
                            kind = ButtonKind.QUIET, testTag = "job-context-expand")
                    }
                    Txt(printer?.config?.identity?.displayName ?: "No printer selected", Nz.type.bodySmall,
                        if (printer == null) c.textMuted else c.text)
                    if (!compactContext || contextExpanded) {
                        printer?.let { Txt("Status: ${it.status.value.state.label}", Nz.type.bodySmall, c.textMuted) }
                        Txt("Profile: ${p.profile?.name ?: p.profileId}", Nz.type.bodySmall, c.textMuted)
                        Txt("Materials: ${slots.joinToString { it.type ?: "unspecified" }}", Nz.type.bodySmall, c.textMuted)
                        Txt(if (environment.latest.isEmpty()) "No current workshop sensor readings."
                            else "Workshop readings: ${environment.latest.size} sensor(s); job-specific links are not recorded.",
                            Nz.type.bodySmall, c.textMuted)
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            NzButton("Printer", { drawer = Drawer.PRINTER }, kind = ButtonKind.QUIET)
                            NzButton("Environment", { state.destination = Destination.ENVIRONMENT }, kind = ButtonKind.QUIET)
                        }
                    }
                }
            }
            if (toolOpen || settingsOpen) {
                val panelWidth = if (Nz.textScale >= 1.5f) (viewportWidth - 24.dp).coerceAtMost(560.dp)
                    else if (drawer == Drawer.PROCESS) 440.dp else 360.dp
                val panel = Modifier.align(Alignment.TopEnd).padding(top = 12.dp, end = 12.dp, bottom = 12.dp)
                    .width(panelWidth).heightIn(max = maxHeight - 24.dp)
                    .clip(RoundedCornerShape(14.dp)).background(c.surface.copy(alpha = 0.97f)).border(1.dp, c.line, RoundedCornerShape(14.dp))
                if (drawer == Drawer.PROCESS && !toolOpen) Column(panel.fillMaxHeight().padding(10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    DrawerTitle("Print settings", { drawer = null })
                    if (Nz.textScale >= 1.5f) NzButton("Reset view", { camera.reset() }, kind = ButtonKind.QUIET,
                        testTag = "drawer-reset-view")
                    val profileValues = profileValuesFor(p)
                    if (profileValues == null) Txt("Loading print settings…", Nz.type.bodySmall, c.textMuted)
                    else profileValues.onSuccess { values ->
                        com.nozzleitall.desktop.settings.SettingsSheet(com.nozzleitall.desktop.settings.SettingsCatalog.bundled, values, p, Modifier.weight(1f).fillMaxWidth())
                    }.onFailure { Txt("Print settings unavailable: ${it.message}", Nz.type.bodySmall, c.danger) }
                } else Column(panel.verticalScroll(rememberScrollState()).padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    when {
                        toolOpen && p.paintKind != null -> PaintPanel(p)
                        toolOpen && drawer == Drawer.CUT && sel != null -> CutPanel(p, sel) { drawer = null }
                        toolOpen && drawer == Drawer.AI -> AutoPaintPanel(p) { drawer = null }
                        drawer == Drawer.PRINTER -> { DrawerTitle("Printer", { drawer = null }); StepPrinter(state) }
                        drawer == Drawer.FILAMENT -> { DrawerTitle("Filament", { drawer = null }); MaterialsSection(state) }
                        drawer == Drawer.SEND && done != null -> { DrawerTitle("Send", { drawer = null }); SendDrawer(state, done) }
                    }
                    if (Nz.textScale >= 1.5f) NzButton("Reset view", { camera.reset() }, kind = ButtonKind.QUIET,
                        testTag = "drawer-reset-view")
                }
            }
            if (p.showPlateOverview && p.plateNames.size > 1) {
                val projectId = p.manifest?.projectId
                val projectRevision = p.manifest?.revision
                var progressRefresh by remember(projectId, projectRevision) { mutableIntStateOf(0) }
                var printProgress by remember(projectId, projectRevision) { mutableStateOf<Map<String, com.nozzleitall.desktop.PlatePrintProgress>?>(null) }
                var progressProblem by remember(projectId, projectRevision) { mutableStateOf(false) }
                LaunchedEffect(projectId, projectRevision, progressRefresh) {
                    if (projectId != null && projectRevision != null) {
                        try {
                            printProgress = withContext(kotlinx.coroutines.Dispatchers.IO) {
                                state.fleet.projectPlateProgress(projectId, projectRevision)
                            }
                            progressProblem = false
                        } catch (e: kotlinx.coroutines.CancellationException) {
                            throw e
                        } catch (_: Exception) {
                            progressProblem = true
                        }
                    }
                }
                Card(Modifier.align(Alignment.Center).widthIn(max = 540.dp).heightIn(max = 560.dp)) {
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Txt("Plates in ${p.name}", Nz.type.title, modifier = Modifier.weight(1f))
                        NzButton("Refresh progress", { progressRefresh++ }, kind = ButtonKind.QUIET,
                            enabled = projectId != null && projectRevision != null)
                        NzButton("Close", { p.showPlateOverview = false }, kind = ButtonKind.QUIET)
                    }
                    Txt("Choose a plate to prepare or slice. Print results are for saved revision ${projectRevision ?: "not recorded"}; machine completion and physical acceptance are tracked separately.", Nz.type.bodySmall, c.textMuted)
                    Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        p.plateNames.forEachIndexed { i, plateName ->
                            val plateId = p.plateIds.getOrNull(i)
                            val queued = state.fleet.queue.value.count { it.projectId == projectId && it.projectRevision == projectRevision && it.plateId == plateId && plateId != null }
                            val progress = plateId?.let { printProgress?.get(it) }
                            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                                Column(Modifier.weight(1f)) {
                                    Txt(plateName, Nz.type.label)
                                    Txt("${p.plateItems(i).size} object(s) · ${if (queued > 0) "$queued queued" else if (i == p.currentPlate && p.slice is SliceState.Done) "sliced in this workspace" else "No job queued"}", Nz.type.bodySmall, c.textMuted)
                                    Txt(when {
                                        progress?.physicallyAccepted == true -> "Physical result accepted"
                                        progress?.machineCompleted == true -> "Machine completed; no accepted physical result"
                                        projectId == null || projectRevision == null -> "No linked print record"
                                        progressProblem -> "Print records unavailable"
                                        printProgress == null -> "Checking print records…"
                                        else -> "No machine completion recorded"
                                    }, Nz.type.bodySmall, c.textMuted)
                                }
                                NzButton("Open plate", { p.showPlate(i) }, kind = ButtonKind.SECONDARY,
                                    testTag = "overview-plate-$i")
                            }
                        }
                    }
                }
            }
            // Bottom: what the app sees wrong, the layer slider in the preview, the plates and a hint.
            Column(Modifier.align(Alignment.BottomStart).fillMaxWidth().padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (p.showPreview && done?.preview != null) {
                    val layers = done.preview.layers
                    Floating(Modifier.fillMaxWidth()) {
                        NzButton("−", { p.previewLayer = (p.previewLayer - 1).coerceAtLeast(0) }, kind = ButtonKind.QUIET)
                        LayerSlider(p.previewLayer, layers.size, Modifier.weight(1f)) { p.previewLayer = it }
                        NzButton("+", { p.previewLayer = (p.previewLayer + 1).coerceAtMost(layers.size - 1) }, kind = ButtonKind.QUIET)
                        Txt("Layer ${p.previewLayer + 1} of ${layers.size} · Z ${"%.2f".format(layers[p.previewLayer].z)} mm", Nz.type.metricSmall, c.textMuted)
                    }
                }
                // The full-width advice overlay must not cover AI review's final Apply/Discard controls.
                if (Nz.textScale < 1.5f && !p.showPreview && drawer != Drawer.AI)
                    AdviceStrip(state, onChoosePrinter = { drawer = Drawer.PRINTER })
                if ((!compactWorkspace || onPlate.isNotEmpty() || p.showPreview) &&
                    (Nz.textScale < 1.5f || (!toolOpen && !settingsOpen))) Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.Bottom) {
                    if (!compactWorkspace) Spacer(Modifier.weight(1f))
                    if (compactWorkspace) TooltipArea(tooltip = { Card { Txt("Drag to orbit · Shift-drag to pan · Scroll to zoom", Nz.type.bodySmall) } }) {
                        NzButton("Reset view", { camera.reset() }, Modifier.semantics {
                            contentDescription = "Reset view. Drag to orbit, Shift-drag to pan, scroll to zoom."
                        }, kind = ButtonKind.QUIET, testTag = "plate-reset-view")
                    } else {
                        NzButton("Reset view", { camera.reset() }, kind = ButtonKind.QUIET, testTag = "plate-reset-view")
                        Txt("Drag: move or orbit · Shift: pan · Scroll: zoom", Nz.type.bodySmall, c.textMuted)
                    }
                }
            }
            if (compactWorkspace && compactObjectsOpen) Column(Modifier.align(Alignment.CenterStart).padding(12.dp)
                .widthIn(max = 340.dp).fillMaxHeight(0.85f).clip(RoundedCornerShape(14.dp))
                .background(c.surface).border(1.dp, c.line, RoundedCornerShape(14.dp))
                .verticalScroll(rememberScrollState()).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                NzButton("Close objects", { compactObjectsOpen = false }, kind = ButtonKind.QUIET)
                if (Nz.textScale >= 1.5f && !p.showPreview && drawer != Drawer.AI)
                    AdviceStrip(state, onChoosePrinter = { drawer = Drawer.PRINTER; compactObjectsOpen = false })
                StepObjects(state)
            }
        }
        }
    }
    }
}

/** What the preview's colours mean, and a switch between colouring by line type, filament and speed. */
@Composable
private fun PreviewLegend(p: PrepareState, preview: GcodePreview, view: PreviewView, slots: List<com.nozzleitall.project.ProjectManifest.MaterialSlot>) {
    val c = Nz.colors
    val shape = RoundedCornerShape(14.dp)
    Column(Modifier.width(250.dp).clip(shape).background(c.surface.copy(alpha = 0.94f)).border(1.dp, c.line, shape).padding(10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(c.surfaceSunken).padding(2.dp), horizontalArrangement = Arrangement.spacedBy(2.dp)) {
            PreviewView.entries.forEach { v ->
                val on = v == view
                Box(Modifier.weight(1f).clip(RoundedCornerShape(6.dp)).background(if (on) c.accent else Color.Transparent).selectable(on, role = Role.Tab) { p.previewView = v }.padding(vertical = 5.dp)
                    .semantics { testTag = "preview-view-${v.name.lowercase()}" }, contentAlignment = Alignment.Center) { Txt(v.label, Nz.type.bodySmall, if (on) c.onAccent else c.textMuted, maxLines = 1) }
            }
        }
        fun entry(colour: Color, label: String) = @Composable {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Box(Modifier.size(12.dp).clip(RoundedCornerShape(3.dp)).background(colour)); Txt(label, Nz.type.bodySmall, maxLines = 1)
            }
        }
        when (view) {
            PreviewView.LINE_TYPE -> preview.kindsUsed.forEach { k ->
                val f = GcodePreview.FEATURES.getOrNull(k); entry(Color(f?.second ?: 0xFF8C8C8C), f?.first ?: "Other")()
            }
            PreviewView.TOOL -> preview.toolsUsed.forEach { t ->
                val slot = slots.getOrNull(t); entry(parseHex(slot?.colorHex) ?: c.accent, "${t + 1} · " + (slot?.type ?: "Filament"))()
            }
            PreviewView.SPEED -> {
                val (lo, hi) = preview.speedRange
                Box(Modifier.fillMaxWidth().height(10.dp).clip(RoundedCornerShape(5.dp)).background(
                    androidx.compose.ui.graphics.Brush.horizontalGradient((0..8).map { Color(GcodePreview.speedColour(it / 8f)) })))
                Row { Txt("${lo.toInt()} mm/s", Nz.type.bodySmall, c.textMuted, modifier = Modifier.weight(1f)); Txt("${hi.toInt()} mm/s", Nz.type.bodySmall, c.textMuted) }
            }
        }
    }
}

/** A setting that opens a drawer: its current value, lit while the drawer is open. */
@Composable
private fun BarChip(label: String, on: Boolean, tag: String, onClick: () -> Unit, content: (@Composable RowScope.() -> Unit)? = null) {
    val c = Nz.colors
    val shape = RoundedCornerShape(10.dp)
    Row(Modifier.clip(shape).background(if (on) c.accent.copy(alpha = 0.14f) else c.surfaceSunken).border(1.dp, if (on) c.accent else c.line, shape)
        .clickable(onClickLabel = label) { onClick() }.padding(horizontal = 10.dp, vertical = 6.dp).semantics { testTag = tag },
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        content?.invoke(this)
        Txt(label, Nz.type.bodySmall, if (on) c.accent else c.text, maxLines = 1)
        Txt("▾", Nz.type.bodySmall, c.textMuted)
    }
}

/** The bar across the top of the Workspace: the project, the printer / filament / print profile, the plate and preview views, and Slice. */
@Composable
private fun WorkspaceBar(state: AppState, drawer: Drawer?, toggle: (Drawer) -> Unit) {
    val p = state.prepare
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val compact = maxWidth < 1250.dp
        val narrow = maxWidth < 750.dp
        Column(Modifier.fillMaxWidth()) {
            Row(Modifier.fillMaxWidth().then(if (narrow) Modifier.horizontalScroll(rememberScrollState()) else Modifier)
                .padding(horizontal = 12.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                WorkspaceProjectControls(state)
                if (compact && !narrow) {
                    Spacer(Modifier.weight(1f))
                    WorkspaceSliceAction(state, toggle)
                } else if (!compact) {
                    WorkspaceContextChips(p, drawer, toggle)
                    WorkspaceViewToggle(p)
                    WorkspaceSliceAction(state, toggle)
                }
            }
            if (narrow) Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
                .padding(start = 12.dp, end = 12.dp, bottom = 10.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                WorkspaceSliceAction(state, toggle)
            }
            if (narrow) {
                FlowRow(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 10.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    WorkspaceContextChipItems(p, drawer, toggle)
                }
                Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 10.dp)) {
                    WorkspaceViewToggle(p)
                }
            } else if (compact) Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 10.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                WorkspaceContextChips(p, drawer, toggle)
                WorkspaceViewToggle(p)
            }
        }
    }
}

@Composable
private fun RowScope.WorkspaceProjectControls(state: AppState) {
    val p = state.prepare
    com.nozzleitall.desktop.settings.DenseInput(p.name, { p.name = it; p.dirty = true }, "Project name",
        Modifier.width(if (Nz.textScale >= 1.5f) 250.dp else 170.dp))
    NzButton("Save", { runCatching { p.save() }.onFailure { p.notice = "Couldn't save: ${it.message}" } },
        kind = if (p.dirty) ButtonKind.SECONDARY else ButtonKind.QUIET, enabled = p.items.isNotEmpty(), testTag = "save-project")
    com.nozzleitall.desktop.settings.IconToggle(NzIcon.IMPORT, "Add model", false) {
        chooseFiles("Add a model", listOf("stl", "3mf", "obj")).forEach { f ->
            runCatching { p.importModel(f) }.onFailure { p.notice = it.message }
        }
    }
    com.nozzleitall.desktop.settings.IconToggle(NzIcon.PROJECTS, "Projects", false) { state.destination = Destination.PROJECTS }
    if (p.dirty) Box(Modifier.size(8.dp).clip(CircleShape).background(Nz.status.paused).semantics { contentDescription = "Unsaved changes" })
}

@Composable
private fun RowScope.WorkspaceContextChips(p: PrepareState, drawer: Drawer?, toggle: (Drawer) -> Unit) {
    Row(Modifier.weight(1f).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.CenterVertically) {
        WorkspaceContextChipItems(p, drawer, toggle)
    }
}

@Composable
private fun WorkspaceContextChipItems(p: PrepareState, drawer: Drawer?, toggle: (Drawer) -> Unit) {
    val c = Nz.colors
    BarChip(p.printer()?.config?.identity?.displayName ?: "No printer", drawer == Drawer.PRINTER, "chip-printer", { toggle(Drawer.PRINTER) })
    val slots = p.materials()
    BarChip(if (slots.size == 1) slots.first().type ?: "Filament" else "${slots.size} filaments", drawer == Drawer.FILAMENT, "chip-filament", { toggle(Drawer.FILAMENT) }) {
        slots.take(6).forEach { m -> Box(Modifier.size(12.dp).clip(CircleShape).background(parseHex(m.colorHex) ?: c.surfaceRaised).border(1.dp, c.line, CircleShape)) }
    }
    BarChip(p.currentProcess()?.displayLabel ?: p.preset.label, drawer == Drawer.PROCESS, "chip-process", { toggle(Drawer.PROCESS) })
}

@Composable
private fun WorkspaceViewToggle(p: PrepareState) {
    val done = p.slice as? SliceState.Done
    Floating {
        ViewToggle("Plate", NzIcon.PREPARE, !p.showPreview, true) { p.showPreview = false }
        ViewToggle("Preview", NzIcon.LAYERS, p.showPreview, done?.preview != null) { p.showPreview = true }
    }
}

@Composable
private fun RowScope.WorkspaceSliceAction(state: AppState, toggle: (Drawer) -> Unit) {
    val p = state.prepare
    when (val s = p.slice) {
        SliceState.Idle, SliceState.Cancelled, is SliceState.Failed ->
            NzButton("Slice", { p.slice(state.scope) }, kind = ButtonKind.PRIMARY, icon = NzIcon.SLICE,
                enabled = p.plateItems().isNotEmpty(), testTag = "slice")
        is SliceState.Running -> {
            Txt(s.stage, Nz.type.bodySmall, Nz.colors.textMuted, maxLines = 1)
            Box(Modifier.width(if (Nz.textScale >= 1.5f) 64.dp else 120.dp)) { ProgressBar(s.progress, label = "Slicing progress") }
            NzButton("Cancel", { p.cancelSlice() }, kind = ButtonKind.QUIET, icon = NzIcon.CLOSE)
        }
        is SliceState.Done -> {
            val st = s.result.stats
            Txt(listOfNotNull(formatDuration(st.seconds), st.grams?.let { "%.0f g".format(it) }).joinToString(" · "), Nz.type.metricSmall, maxLines = 1)
            com.nozzleitall.desktop.settings.IconToggle(NzIcon.SLICE, "Slice again", false) { p.slice(state.scope) }
            NzButton("Send", { toggle(Drawer.SEND) }, kind = ButtonKind.PRIMARY, icon = NzIcon.SEND, testTag = "open-send")
        }
    }
}

/** The Send step: the slice's numbers and warnings, then send, export or queue. */
@Composable
private fun SendDrawer(state: AppState, s: SliceState.Done) {
    val p = state.prepare
    val c = Nz.colors
    val st = s.result.stats
    if (Nz.textScale >= 1.5f) Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Metric("Time", formatDuration(st.seconds))
        Metric("Material", st.grams?.let { "%.1f g".format(it) } ?: "–")
        Metric("Layers", "${st.layers ?: "–"}")
    } else Row(horizontalArrangement = Arrangement.spacedBy(18.dp)) {
        Metric("Time", formatDuration(st.seconds)); Metric("Material", st.grams?.let { "%.1f g".format(it) } ?: "–"); Metric("Layers", "${st.layers ?: "–"}")
    }
    if (st.toolChanges > 0) Txt("${st.toolChanges} toolhead changes", Nz.type.bodySmall, c.textMuted)
    s.result.warnings.forEach { Banner(it, BannerKind.WARNING) }
    val outside = p.outOfBounds().map { it.name }
    outside.forEach { Banner("$it is outside the selected printer's build area; move it onto the plate before queuing or sending.", BannerKind.DANGER) }
    SendPanel(state)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        NzButton("Export file", { chooseSaveFile("Export sliced file", p.name + ".gcode")?.let { t -> s.result.gcode.copyTo(t, overwrite = true) } }, kind = ButtonKind.QUIET, icon = NzIcon.EXPORT)
        NzButton("Add to queue", {
            val printer = p.printer()
            val toolMap = if (printer?.capabilities?.value?.multiMaterial == true && p.materials().size > 1) p.materials().map { (it.toolhead ?: (it.slot - 1)) } else emptyList()
            runCatching {
                state.fleet.enqueue(p.name, s.result.gcode, printer?.config?.identity?.id, toolMap,
                    s.savedProjectId, s.savedProjectRevision, s.savedPlateId, s.targetProfileId,
                    s.result.engineSha256, s.result.inputSha256)
            }.onSuccess { p.notice = "Added to the print queue on the Jobs page." }
                .onFailure { p.notice = "Queue records need recovery: ${it.message}" }
        }, kind = ButtonKind.QUIET, enabled = outside.isEmpty(), testTag = "add-to-queue")
    }
}

/** What the app can already see is wrong with the plate, one line each, with the fix when it has one. Each can be dismissed. */
@Composable
private fun AdviceStrip(state: AppState, onChoosePrinter: () -> Unit) {
    val p = state.prepare
    val c = Nz.colors
    var dismissed by remember { mutableStateOf(setOf<String>()) }
    val onPlate = p.plateItems()
    val advice = PrepareAdvice.compute(PrepareAdvice.Input(
        offPlate = p.outOfBounds().map { it.name }, hasPrinter = p.printer() != null,
        openEdges = onPlate.associate { it.name to it.openEdges }, objectCount = onPlate.size, anyPrinterSaved = state.fleet.order.value.isNotEmpty())).filter { it.id !in dismissed }
    advice.forEach { a ->
        val act = { when (a.action) { PrepareAdvice.ARRANGE -> p.arrange(); PrepareAdvice.FIND_PRINTER -> { state.findPrinterRequested = true; state.destination = Destination.FLEET }; else -> onChoosePrinter() } }
        if (Nz.textScale >= 1.5f) Card(Modifier.fillMaxWidth()) {
            Txt(a.text, Nz.type.bodySmall, c.text)
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                if (a.action != null) NzButton(a.actionLabel ?: "Fix", act, kind = ButtonKind.SECONDARY, testTag = "advice-${a.id}")
                NzButton("Dismiss", { dismissed = dismissed + a.id }, kind = ButtonKind.QUIET)
            }
        } else Floating(Modifier.fillMaxWidth()) {
            Icon(NzIcon.ALERT, Nz.status.paused, 18.dp, modifier = Modifier.padding(start = 6.dp))
            Txt(a.text, Nz.type.bodySmall, c.text, modifier = Modifier.weight(1f).padding(horizontal = 6.dp))
            if (a.action != null) NzButton(a.actionLabel ?: "Fix", act, kind = ButtonKind.SECONDARY, testTag = "advice-${a.id}")
            NzButton("Dismiss", { dismissed = dismissed + a.id }, kind = ButtonKind.QUIET)
        }
    }
}

/** A pill that floats over the viewport. */
@Composable
private fun Floating(modifier: Modifier = Modifier, content: @Composable RowScope.() -> Unit) {
    val c = Nz.colors
    val shape = RoundedCornerShape(14.dp)
    Row(modifier.clip(shape).background(c.surface.copy(alpha = 0.94f)).border(1.dp, c.line, shape).padding(6.dp),
        horizontalArrangement = Arrangement.spacedBy(4.dp), verticalAlignment = Alignment.CenterVertically, content = content)
}

@Composable
private fun ViewToggle(label: String, icon: NzIcon, on: Boolean, enabled: Boolean, onClick: () -> Unit) =
    NzButton(label, onClick, kind = if (on) ButtonKind.PRIMARY else ButtonKind.QUIET, icon = icon, enabled = enabled)

/**
 * One part of the panel: a heading that folds it away, with a one-line [summary] of its current choice shown while
 * folded, so the whole setup can be read at a glance.
 */
@Composable
private fun Section(title: String, summary: String, initiallyOpen: Boolean = true, action: (@Composable () -> Unit)? = null, bare: Boolean = false, content: @Composable ColumnScope.() -> Unit) {
    val c = Nz.colors
    if (bare) { Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp), content = content); return }
    var open by remember(title) { mutableStateOf(initiallyOpen) }
    val shape = RoundedCornerShape(NozzleTokens.Radius.card)
    Column(Modifier.fillMaxWidth().clip(shape).background(c.surface).border(1.dp, c.line, shape).padding(horizontal = 12.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(Modifier.weight(1f).clip(RoundedCornerShape(6.dp)).clickable(onClickLabel = if (open) "Fold $title" else "Open $title") { open = !open }
                .semantics(mergeDescendants = true) {}, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Txt(if (open) "▾" else "▸", Nz.type.label, c.textMuted)
                Txt(title, Nz.type.label)
                Txt(if (open) "" else summary, Nz.type.bodySmall, c.textMuted, modifier = Modifier.weight(1f), maxLines = 1)
            }
            action?.invoke()
        }
        if (open) content()
    }
}

@Composable
private fun StepPrinter(state: AppState) {
    val p = state.prepare
    val c = Nz.colors
    var query by remember { mutableStateOf("") }
    var choosing by remember { mutableStateOf(false) }
    var showPresetChanges by remember(p.file) { mutableStateOf(false) }
    var comparisonRetry by remember(p.file) { mutableIntStateOf(0) }
    val presetReview by key(p.profileId, p.nozzle, p.processId, p.presetSnapshot, p.presetSnapshotProblem, p.materialSelection(),
        p.preset, p.overrides.toMap(), p.editorGeneration, comparisonRetry) {
        produceState<Result<PrepareState.PresetUpdateReview?>?>(null) {
            value = if (p.presetSnapshotProblem != null) Result.success(null)
                else withContext(Dispatchers.IO) { runCatching { p.presetUpdateReview() } }
        }
    }
    val savedPreferredId = p.manifest?.printer?.printerId
    val preferred = savedPreferredId?.let { state.fleet.printers[it] }
    var showAlternatives by remember(savedPreferredId) { mutableStateOf(preferred == null) }
    val printerName = p.printer()?.config?.identity?.displayName ?: "None (export only)"
    Section("Printer", printerName + " · " + (p.profile?.model ?: p.profileId),
        action = { com.nozzleitall.desktop.settings.IconToggle(NzIcon.TUNE, "Printer settings", p.settingsScope == com.nozzleitall.desktop.settings.Scope.PRINTER) {
            p.settingsScope = if (p.settingsScope == com.nozzleitall.desktop.settings.Scope.PRINTER) com.nozzleitall.desktop.settings.Scope.PROCESS else com.nozzleitall.desktop.settings.Scope.PRINTER } }) {
        val ids = state.fleet.order.value
        val choices = listOf(com.nozzleitall.desktop.settings.Choice("", "None (export only)")) +
            ids.sortedByDescending { it == savedPreferredId }.mapNotNull { id -> state.fleet.printers[id]?.let {
                com.nozzleitall.desktop.settings.Choice(id,
                    "${if (id == savedPreferredId) "Preferred · " else ""}${it.config.identity.displayName} · last reported ${it.status.value.state.label}")
            } }
        if (savedPreferredId != null && preferred == null)
            Txt("The project's preferred printer is not available on this computer. Choose an alternative or export the file.",
                Nz.type.bodySmall, c.textMuted)
        preferred?.let { entry ->
            Txt("Preferred: ${entry.config.identity.displayName} · last reported ${entry.status.value.state.label}",
                Nz.type.bodySmall, c.textMuted)
            if (p.printerId != savedPreferredId) NzButton("Use preferred printer", { p.choosePrinter(savedPreferredId) },
                kind = ButtonKind.SECONDARY)
            NzButton(if (showAlternatives) "Hide alternatives" else "Show alternatives",
                { showAlternatives = !showAlternatives }, kind = ButtonKind.QUIET)
        }
        if (preferred == null || showAlternatives || preferred.status.value.state != PrinterState.READY)
            com.nozzleitall.desktop.settings.DenseSelect("Printer", choices, p.printerId ?: "", Modifier.fillMaxWidth()) {
                v -> p.choosePrinter(v.ifBlank { null })
            }
        // Slicing needs only a profile. It is independent of the connection, so any printer can be prepared for, offline.
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Txt("Profile", Nz.type.bodySmall, c.textMuted)
            Txt(p.profile?.let { "${it.vendor} · ${it.model}" } ?: p.profileId, Nz.type.bodySmall, modifier = Modifier.weight(1f), maxLines = 1)
            Txt(if (choosing) "Done" else "Change", Nz.type.label, c.accent, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable { choosing = !choosing }.padding(4.dp))
        }
        if (choosing) {
            com.nozzleitall.desktop.settings.DenseInput(query, { query = it }, "Search printer models", Modifier.fillMaxWidth(), placeholder = "Snapmaker, Prusa, Bambu, Voron…")
            ProfileCatalog.search(query).take(8).forEach { pr ->
                Txt("${pr.vendor} · ${pr.model}", Nz.type.bodySmall, if (p.profileId == pr.id) c.accent else c.text, maxLines = 1,
                    modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).clickable { p.profileId = pr.id; p.changed(); choosing = false }.padding(horizontal = 6.dp, vertical = 5.dp))
            }
            Txt("${ProfileCatalog.all.size} printer profiles. A profile means Nozzle can slice for that printer; it doesn't mean the printer has been tested.",
                Nz.type.bodySmall, c.textMuted)
        }
        p.presetSnapshotProblem?.let { problem ->
            Txt(problem, Nz.type.bodySmall, c.danger)
            NzButton("Use current bundled presets", { runCatching { p.applyPresetUpdate() }.onFailure { p.notice = it.message } },
                kind = ButtonKind.SECONDARY)
        }
        if (p.manifest != null && p.presetSnapshot == null && p.presetSnapshotProblem == null) {
            Txt("This project has no saved preset snapshot. Review the current printer and material settings before recording them.",
                Nz.type.bodySmall, c.textMuted)
            NzButton("Record current presets", { runCatching { p.applyPresetUpdate() }.onFailure { p.notice = it.message } },
                kind = ButtonKind.SECONDARY)
        }
        presetReview?.onFailure { error ->
            Txt("Preset comparison unavailable: ${error.message}", Nz.type.bodySmall, c.danger)
        }
        val computedReview = presetReview?.getOrNull()
        val reviewed = computedReview?.takeIf { p.reviewSelectionMatches(it) && p.presetSnapshotProblem == null }
        if (computedReview != null && reviewed == null && p.presetSnapshotProblem == null) {
            Txt("The printer or material selection changed while the preset comparison was prepared. Refresh it before applying an update.",
                Nz.type.bodySmall, c.textMuted)
            NzButton("Refresh preset comparison", { comparisonRetry++ }, kind = ButtonKind.SECONDARY)
        }
        val changes = reviewed?.changes.orEmpty()
        if (p.presetSnapshot != null && p.presetSnapshotProblem == null && presetReview?.isSuccess == true && presetReview?.getOrNull() == null) {
            Txt("The saved preset belongs to a different printer or variant. Review the selected printer and material settings before recording its current presets.",
                Nz.type.bodySmall, c.textMuted)
            NzButton("Use selected printer presets", { runCatching { p.applyPresetUpdate() }.onFailure { p.notice = it.message } },
                kind = ButtonKind.SECONDARY)
        }
        if (p.presetSnapshot != null && changes.isNotEmpty()) {
            Txt("Bundled preset update available · ${changes.size} changed setting${if (changes.size == 1) "" else "s"}. The saved version remains in use.",
                Nz.type.bodySmall, c.textMuted)
            NzButton(if (showPresetChanges) "Hide preset changes" else "Review preset changes",
                { showPresetChanges = !showPresetChanges }, kind = ButtonKind.SECONDARY)
            if (showPresetChanges) {
                val overridden = changes.mapNotNull { change ->
                    change.substringAfter(" · ", "").substringBefore(": ").takeIf { it.isNotBlank() && it in p.overrides }
                }.distinct()
                if (overridden.isNotEmpty()) Txt("Project overrides still take precedence for: ${overridden.joinToString()}. Review their effective values in Print settings after applying.",
                    Nz.type.bodySmall, c.textMuted)
                LazyColumn(Modifier.fillMaxWidth().heightIn(max = 220.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    itemsIndexed(changes) { _, change ->
                        Txt(if (change.length <= 240) change else change.take(240) + "… (export comparison for full value)",
                            Nz.type.bodySmall, c.textMuted)
                    }
                }
                NzButton("Export complete preset comparison", {
                    if (reviewed == null || !p.reviewSelectionMatches(reviewed)) {
                        p.notice = "The preset selection changed. Review the comparison again before exporting."
                    } else chooseSaveFile("Export preset comparison", p.name + "-preset-comparison.txt")?.let { target ->
                        runCatching { writePresetComparison(changes, target) }
                            .onFailure { p.notice = "Preset comparison could not be exported: ${it.message}" }
                    }
                }, kind = ButtonKind.QUIET)
                NzButton("Apply bundled preset update", { runCatching { p.applyPresetUpdate(reviewed) }.onFailure { p.notice = it.message } },
                    kind = ButtonKind.PRIMARY)
            }
        }
        PrinterSetupRows(p)
    }
}

/**
 * Bed type and the nozzles, as Snapmaker Orca's printer card shows them: the bed types this printer offers (fixed at its
 * default when it offers no choice), then one tab per nozzle with its diameter and flow (Standard, or High Flow where the
 * printer has high-flow nozzles).
 */
@Composable
private fun PrinterSetupRows(p: PrepareState) {
    val c = Nz.colors
    val beds = remember(p.profileId, p.nozzle) { p.beds() }
    val machine = remember(p.profileId, p.nozzle) { p.machineJson() }
    val nozzles = remember(p.profileId, p.nozzle) { PrinterSetup.nozzles(machine) }
    val highFlow = remember(p.profileId, p.nozzle) { PrinterSetup.supportsHighFlow(machine) }
    if (nozzles.size > 1 && p.library() != null && p.machineVariant() != null)
        Txt("Changing the diameter changes every nozzle to it.", Nz.type.bodySmall, c.textMuted)
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Txt("Bed type", Nz.type.bodySmall, c.textMuted, modifier = Modifier.width(72.dp))
        if (beds.enabled) com.nozzleitall.desktop.settings.DenseSelect("Bed type", beds.choices.map { com.nozzleitall.desktop.settings.Choice(it.value, it.label) },
            p.effectiveBedType(), Modifier.weight(1f)) { v -> p.bedType = v; p.changed() }
        else Txt(beds.choices.firstOrNull { it.value == beds.default }?.label ?: beds.default, Nz.type.bodySmall, modifier = Modifier.weight(1f))
    }
    var tab by remember(p.profileId) { mutableStateOf(0) }
    if (nozzles.size > 1) Row(horizontalArrangement = Arrangement.spacedBy(2.dp)) {
        nozzles.indices.forEach { i ->
            val on = tab == i
            Txt("Nozzle ${i + 1}", Nz.type.label, if (on) c.accent else c.textMuted, modifier = Modifier.clip(RoundedCornerShape(6.dp))
                .background(if (on) c.accent.copy(alpha = 0.14f) else Color.Transparent).clickable { tab = i }.padding(horizontal = 8.dp, vertical = 4.dp))
        }
    }
    val i = tab.coerceIn(0, nozzles.lastIndex)
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Txt(if (nozzles.size > 1) "Diameter" else "Nozzle", Nz.type.bodySmall, c.textMuted, modifier = Modifier.width(72.dp))
        // The printer's nozzle sizes (its profile family); choosing one switches every nozzle, as Snapmaker Orca does.
        val sizes = p.library()?.machines?.map { it.nozzle }.orEmpty()
        if (sizes.size > 1) com.nozzleitall.desktop.settings.DenseSelect("Nozzle diameter", sizes.map { com.nozzleitall.desktop.settings.Choice(it, "$it mm") },
            p.machineVariant()?.nozzle ?: nozzles[i], Modifier.weight(1f)) { v -> p.chooseNozzle(v) }
        else Txt("${nozzles[i]} mm", Nz.type.bodySmall, modifier = Modifier.weight(1f))
        Txt("Flow", Nz.type.bodySmall, c.textMuted)
        if (highFlow) com.nozzleitall.desktop.settings.DenseSelect("Nozzle ${i + 1} flow",
            listOf(com.nozzleitall.desktop.settings.Choice("standard", "Standard"), com.nozzleitall.desktop.settings.Choice("high_flow", "High Flow")),
            p.nozzleFlows.getOrElse(i) { "standard" }, Modifier.width(130.dp)) { v ->
            while (p.nozzleFlows.size <= i) p.nozzleFlows.add("standard"); p.nozzleFlows[i] = v; p.changed() }
        else Txt("Standard", Nz.type.bodySmall, modifier = Modifier.width(130.dp))
    }
}

@Composable
private fun MaterialsSection(state: AppState) {
    val p = state.prepare
    val c = Nz.colors
    val slots = p.materials()
    val fromPrinter = p.printer()?.status?.value?.toolheads?.any { it.material != null } == true
    Section("Filament", slots.joinToString(" · ") { "${it.slot} ${it.type ?: "?"}" },
        action = { com.nozzleitall.desktop.settings.IconToggle(NzIcon.TUNE, "Material settings", p.settingsScope == com.nozzleitall.desktop.settings.Scope.FILAMENT) {
            p.settingsScope = if (p.settingsScope == com.nozzleitall.desktop.settings.Scope.FILAMENT) com.nozzleitall.desktop.settings.Scope.PROCESS else com.nozzleitall.desktop.settings.Scope.FILAMENT } }) {
        if (fromPrinter) Txt("As loaded in ${p.printer()?.config?.identity?.displayName}", Nz.type.bodySmall, c.textMuted)
        if (p.printer() != null) NzButton("Sync filament from printer", { p.notice = p.syncFromPrinter() }, Modifier.fillMaxWidth(), kind = ButtonKind.SECONDARY, icon = NzIcon.IMPORT, testTag = "sync-filament")
        // Two columns of slots: the number on the material's colour, then the filament it slices with. Click to change it.
        var editingSlot by remember { mutableStateOf<Int?>(null) }
        val library = p.filamentLibrary()
        slots.chunked(2).forEach { pair ->
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                pair.forEach { s ->
                    val name = s.filamentProfile?.let { id -> library.firstOrNull { it.id == id }?.displayName } ?: listOfNotNull(s.vendor, s.type).joinToString(" ").ifBlank { "?" }
                    Row(Modifier.weight(1f).height(30.dp).clip(RoundedCornerShape(6.dp)).background(c.surfaceSunken)
                        .border(1.dp, if (editingSlot == s.slot) c.accent else c.line, RoundedCornerShape(6.dp))
                        .clickable(onClickLabel = "Change slot ${s.slot}'s filament") { editingSlot = if (editingSlot == s.slot) null else s.slot }
                        .semantics(mergeDescendants = true) { contentDescription = "Slot ${s.slot}: $name ${s.colorHex}" }, verticalAlignment = Alignment.CenterVertically) {
                        SlotBadge(s.slot, s.colorHex)
                        Txt(name, Nz.type.bodySmall, modifier = Modifier.padding(horizontal = 8.dp).weight(1f), maxLines = 1)
                    }
                }
                if (pair.size == 1) Spacer(Modifier.weight(1f))
            }
        }
        editingSlot?.let { id -> slots.firstOrNull { it.slot == id }?.let { SlotEditor(p, it, library, fromPrinter) { editingSlot = null } } }
        // Flushing volumes between the slots (Snapmaker Orca's button, shown whenever there is more than one filament).
        var flushing by remember { mutableStateOf(false) }
        if (slots.size > 1) NzButton(if (p.editedFlush() == null) "Flushing volumes" else "Flushing volumes (edited)", { flushing = true },
            kind = ButtonKind.QUIET, testTag = "flushing-volumes")
        if (flushing) FlushVolumesWindow(p) { flushing = false }
        // Painted models: which slot prints each of the model's own colours.
        p.items.filter { it.painted.isNotEmpty() }.forEach { item -> ModelColours(p, item, slots) }
        // Mixed filaments (OrcaSlicer's colour mixing), wherever the printer or profile offers them.
        if (com.nozzleitall.printer.ext.MixedFilamentFormat.FEATURE in p.features() && slots.size >= 2) ColourMixingSection(p)
    }
}

@Composable
private fun ModelColours(p: PrepareState, item: PrepItem, slots: List<com.nozzleitall.project.ProjectManifest.MaterialSlot>) {
    val c = Nz.colors
    Row(Modifier.fillMaxWidth().padding(top = 4.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Txt("Colours in ${item.name}", Nz.type.label, c.text, modifier = Modifier.weight(1f), maxLines = 1)
        Txt("Match", Nz.type.label, c.accent, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable(onClickLabel = "Match the model's colours to the nearest loaded filament") {
            p.matchByColour(item) }.padding(4.dp))
    }
    // Loaded filaments, then any Full Spectrum mixes: a model colour can print as either.
    val choices = p.allSlots().map { (id, label) -> com.nozzleitall.desktop.settings.Choice(id.toString(), "$id · $label") }
    Row(Modifier.fillMaxWidth().height(28.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Box(Modifier.size(16.dp))
        Txt("Rest of the model", Nz.type.bodySmall, c.textMuted, modifier = Modifier.weight(1f), maxLines = 1)
        Txt("→", Nz.type.bodySmall, c.textMuted)
        Box(Modifier.size(16.dp).clip(RoundedCornerShape(4.dp)).background(parseHex(p.slotHex(item.slot)) ?: c.accent))
        com.nozzleitall.desktop.settings.DenseSelect("Slot for the rest of the model", choices, item.slot.toString(), Modifier.width(140.dp)) { v -> v.toIntOrNull()?.let { item.slot = it; p.changed() } }
    }
    item.painted.forEach { n ->
        val src = item.sources.firstOrNull { it.index == n }
        Row(Modifier.fillMaxWidth().height(28.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(Modifier.size(16.dp).clip(RoundedCornerShape(4.dp)).background(parseHex(src?.colorHex) ?: c.surfaceSunken).border(1.dp, c.line, RoundedCornerShape(4.dp)))
            Txt(src?.name?.substringBefore(" @") ?: src?.type ?: "Colour $n", Nz.type.bodySmall, modifier = Modifier.weight(1f), maxLines = 1)
            Txt("→", Nz.type.bodySmall, c.textMuted)
            val slot = item.slotFor(n)
            Box(Modifier.size(16.dp).clip(RoundedCornerShape(4.dp)).background(parseHex(p.slotHex(slot)) ?: c.accent))
            com.nozzleitall.desktop.settings.DenseSelect("Slot for colour $n", choices, slot.toString(), Modifier.width(140.dp)) { v -> v.toIntOrNull()?.let { p.setPaintSlot(item, n, it) } }
        }
    }
}

@Composable
@OptIn(androidx.compose.ui.ExperimentalComposeUiApi::class)
private fun StepObjects(state: AppState) {
    val p = state.prepare
    val c = Nz.colors
    val focus = androidx.compose.ui.platform.LocalFocusManager.current
    val onPlate = p.plateItems()
    // The tab is already called Objects, and Arrange is on the plate's toolbar, so this page has no card heading of its own.
    Section("Objects", "", bare = true) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Txt(if (onPlate.isEmpty()) "Objects" else "Objects (${onPlate.size})", Nz.type.label, modifier = Modifier.weight(1f))
            com.nozzleitall.desktop.settings.IconToggle(NzIcon.IMPORT, "Add model", false) { chooseFiles("Add a model", listOf("stl", "3mf", "obj")).forEach { f -> runCatching { p.importModel(f) }.onFailure { p.notice = it.message } } }
            if (onPlate.size > 1) com.nozzleitall.desktop.settings.IconToggle(NzIcon.MOVE, "Arrange the plate", false) { p.arrange() }
        }
        if (onPlate.isEmpty()) { Txt("Nothing on this plate yet.", Nz.type.bodySmall, c.textMuted); return@Section }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Txt("Select all", Nz.type.label, c.accent, modifier = Modifier.clickable { focus.clearFocus(); p.selectAll() }.padding(4.dp))
            if (p.selectedIds.isNotEmpty()) Txt("Deselect", Nz.type.label, c.accent, modifier = Modifier.clickable { focus.clearFocus(); p.deselect() }.padding(4.dp))
        }
        Txt("Ctrl-click to toggle · Shift-click for a range", Nz.type.bodySmall, c.textMuted)
        val slots = p.materials()
        onPlate.forEach { item ->
            val sel = item.id in p.selectedIds
            Row(Modifier.fillMaxWidth().height(28.dp).clip(RoundedCornerShape(6.dp)).background(if (sel) c.accent.copy(alpha = 0.14f) else Color.Transparent)
                .semantics(mergeDescendants = true) { selected = sel; role = Role.Button; onClick { focus.clearFocus(); p.selectObject(item.id); true } }
                .onKeyEvent { e ->
                    if (e.type == KeyEventType.KeyDown && (e.key == Key.Enter || e.key == Key.Spacebar)) {
                        p.selectObject(item.id, e.isCtrlPressed, e.isShiftPressed, listRange = true); true
                    } else false
                }.focusable()
                .pointerInput(item.id) { awaitEachGesture {
                    awaitFirstDown(requireUnconsumed = false)
                    if (!currentEvent.buttons.isPrimaryPressed) return@awaitEachGesture
                    val up = waitForUpOrCancellation()
                    if (up != null) {
                        val modifiers = currentEvent.keyboardModifiers
                        focus.clearFocus(); p.selectObject(item.id, modifiers.isCtrlPressed, modifiers.isShiftPressed, listRange = true)
                        up.consume()
                    }
                } }.padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Box(Modifier.size(12.dp).clip(RoundedCornerShape(3.dp)).background(parseHex(p.slotHex(item.slot)) ?: c.accent))
                Txt(item.name, Nz.type.bodySmall, if (sel) c.accent else c.text, modifier = Modifier.weight(1f), maxLines = 1)
                Txt("${"%.0f".format(item.footprintW)}×${"%.0f".format(item.footprintD)}×${"%.0f".format(item.height)} mm", Nz.type.bodySmall, c.textMuted)
            }
        }
        val s = onPlate.firstOrNull { it.id == p.selected }
        if (s != null && p.selectedIds.size > 1) {
            Txt("${p.selectedIds.size} objects selected", Nz.type.label, c.accent)
            Txt("Values follow ${s.name}; edits move, turn and scale the group around its centre. Select one object for individual settings.", Nz.type.bodySmall, c.textMuted)
            ObjectRow("Move (mm)") { Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                GroupNumber("X", s.x) { p.editSelection { p.moveSelection(s.id, it, s.y) } }; GroupNumber("Y", s.y) { p.editSelection { p.moveSelection(s.id, s.x, it) } }
            } }
            ObjectRow("Turn together") { GroupNumber("°", s.rotZ) { p.editSelection { p.turnSelection(s.id, it - s.rotZ) } } }
            ObjectRow("Scale together") { GroupNumber("%", s.scale * 100f, positive = true) { p.editSelection { p.resizeSelection(s.id, it / (s.scale * 100f)) } } }
            Txt("Enter or leave a field to apply · Esc to cancel", Nz.type.bodySmall, c.textMuted)
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Txt("Duplicate", Nz.type.label, c.accent, modifier = Modifier.clickable { p.duplicateSelected() }.padding(4.dp))
                Txt("Remove", Nz.type.label, c.danger, modifier = Modifier.clickable { p.removeSelected() }.padding(4.dp))
            }
        }
        if (s != null && p.selectedIds.size == 1) {
            if (s.painted.isNotEmpty()) Txt("This object's colours are painted: choose what each prints as under Filament in the bar above.", Nz.type.bodySmall, c.textMuted)
            else ObjectRow("Material") {
                Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    slots.forEach { m ->
                        val on = s.slot == m.slot
                        Box(Modifier.size(24.dp).clip(RoundedCornerShape(5.dp)).background(parseHex(m.colorHex) ?: c.surfaceSunken)
                            .border(if (on) 2.dp else 1.dp, if (on) c.accent else c.line, RoundedCornerShape(5.dp)).clickable(onClickLabel = "Material ${m.slot}") { s.slot = m.slot; p.changed() },
                            contentAlignment = Alignment.Center) { Txt("${m.slot}", Nz.type.label, if ((parseHex(m.colorHex)?.let { it.red + it.green + it.blue } ?: 0f) > 1.8f) Color(0xFF0D1114) else Color.White) }
                    }
                }
            }
            ObjectRow("Position (mm)") { Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) { ObjectNumber("X", s.x) { s.x = it; p.changed() }; ObjectNumber("Y", s.y) { s.y = it; p.changed() } } }
            ObjectRow("Turn") { ObjectNumber("°", s.rotZ) { s.rotZ = it; p.changed() } }
            ObjectSizeSection(p, s)
            if (p.plateNames.size > 1) ObjectRow("Plate") {
                com.nozzleitall.desktop.settings.DenseSelect("Move to plate", p.plateNames.mapIndexed { i, n -> com.nozzleitall.desktop.settings.Choice("$i", n) }, "${s.plate}",
                    Modifier.width(160.dp)) { v -> v.toIntOrNull()?.let { p.moveToPlate(s, it) } }
            }
            ObjectInfo(s)
            val profileValues = profileValuesFor(p)
            if (profileValues == null) Txt("Loading object settings…", Nz.type.bodySmall, c.textMuted)
            else profileValues.onSuccess { values ->
                ObjectSettingsSection(p, s, values)
                ObjectPartsSection(p, s, values)
                HeightRangesSection(p, s, values)
            }.onFailure { Txt("Object settings unavailable: ${it.message}", Nz.type.bodySmall, c.danger) }
            VariableLayerSection(p, s)
            s.instanceOf?.let { root -> Txt("Instance of ${p.items.firstOrNull { it.id == root }?.name ?: "another object"}: its settings, parts and paint follow that object; edit them there.", Nz.type.bodySmall, c.textMuted) }
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Txt("Duplicate", Nz.type.label, c.accent, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable { p.duplicateSelected() }.padding(4.dp))
                Txt("Add instance", Nz.type.label, c.accent, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable(onClickLabel = "Add an instance that shares this object's settings, parts and paint") { p.addInstance() }.padding(4.dp))
                Txt("Remove", Nz.type.label, c.danger, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable { p.removeSelected() }.padding(4.dp))
            }
        }
        p.outOfBounds().takeIf { it.isNotEmpty() }?.let { Txt("Off the plate: ${it.joinToString { o -> o.name }}", Nz.type.bodySmall, c.danger) }
    }
}

/** The project's plates (Orca's plate list): pick one to show it, rename it in place, add one, remove an empty one. */
@Composable
private fun PlateTabs(p: PrepareState) {
    val c = Nz.colors
    var renaming by remember { mutableStateOf<Int?>(null) }
    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
        p.plateNames.forEachIndexed { i, name ->
            val on = i == p.currentPlate
            if (renaming == i) {
                var text by remember(i) { mutableStateOf(name) }
                com.nozzleitall.desktop.settings.DenseInput(text, { text = it }, "Plate name", Modifier.width(150.dp))
                NzButton("OK", { p.renamePlate(i, text.trim().ifBlank { "Plate ${i + 1}" }); renaming = null }, kind = ButtonKind.PRIMARY)
            } else {
                val count = p.plateItems(i).size
                Row(Modifier.clip(RoundedCornerShape(8.dp)).background(if (on) c.accent.copy(alpha = 0.14f) else c.surfaceSunken)
                    .border(1.dp, if (on) c.accent else c.line, RoundedCornerShape(8.dp))
                    .clickable(onClickLabel = if (on) "Rename $name" else "Show $name") { if (on) renaming = i else p.showPlate(i) }
                    .semantics { role = Role.Tab; selected = on; contentDescription = "$name, $count object(s)" }
                    .padding(horizontal = 10.dp, vertical = 5.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Txt(name, Nz.type.label, if (on) c.accent else c.text, maxLines = 1)
                    Txt("$count", Nz.type.bodySmall, c.textMuted)
                    if (on && count == 0 && p.plateNames.size > 1)
                        Txt("×", Nz.type.label, c.textMuted, modifier = Modifier.clip(RoundedCornerShape(4.dp)).clickable(onClickLabel = "Remove $name") { p.removePlate(i) }.padding(horizontal = 2.dp))
                }
            }
        }
        NzButton("Add plate", { p.addPlate() }, kind = ButtonKind.QUIET, icon = NzIcon.ADD, testTag = "add-plate")
    }
}

/** What the object is: its size, volume and triangles, and open edges when its surface isn't closed (as Orca's object info). */
@Composable
private fun ObjectInfo(s: PrepItem) {
    val c = Nz.colors
    ObjectRow("Volume") { Txt("${"%.1f".format(s.volume / 1000.0)} cm³ · ${"%,d".format(s.mesh.triangleCount)} triangles", Nz.type.bodySmall) }
    if (s.openEdges > 0) ObjectRow("Surface") { Txt("${s.openEdges} open edge${if (s.openEdges == 1) "" else "s"}: it may not slice as expected", Nz.type.bodySmall, c.danger) }
}

/** The plate tools: Arrange, Auto orient (the selection, or everything), Split, Cut, Paint and AI auto-paint for the selected object. */
@Composable
private fun PlateToolbar(p: PrepareState, sel: PrepItem?, drawer: Drawer?, toggle: (Drawer) -> Unit) {
    val idle = p.toolBusy == null
    val single = sel != null && p.selectedIds.size == 1
    NzButton("Arrange", { p.arrange() }, kind = ButtonKind.QUIET, icon = NzIcon.MOVE, enabled = idle, testTag = "plate-arrange")
    NzButton(if (sel == null) "Auto orient all" else "Auto orient", { p.orient() }, kind = ButtonKind.QUIET, enabled = idle, testTag = "plate-orient")
    NzButton("Split", { p.splitSelected() }, kind = ButtonKind.QUIET, enabled = idle && single, testTag = "plate-split")
    NzButton("Cut", { toggle(Drawer.CUT) }, kind = if (drawer == Drawer.CUT) ButtonKind.PRIMARY else ButtonKind.QUIET, enabled = idle && single, testTag = "plate-cut")
    NzButton("Paint", { if (p.paintKind == null) { p.paintKind = PaintOps.Kind.SUPPORT; p.paintState = 1 } else p.stopPainting() },
        kind = if (p.paintKind != null) ButtonKind.PRIMARY else ButtonKind.QUIET, enabled = idle && single, testTag = "plate-paint")
    NzButton("AI auto-paint", { toggle(Drawer.AI) }, kind = if (drawer == Drawer.AI) ButtonKind.PRIMARY else ButtonKind.QUIET,
        enabled = idle && single && p.allSlots().size >= 2, testTag = "plate-autopaint")
    p.toolBusy?.let { Txt("$it…", Nz.type.bodySmall, Nz.colors.accent, modifier = Modifier.padding(horizontal = 8.dp)) }
}

@Composable
private fun DrawerTitle(title: String, onClose: (() -> Unit)?) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Txt(title, Nz.type.title, modifier = Modifier.weight(1f))
        if (onClose != null) NzButton("Close", onClose, kind = ButtonKind.QUIET)
    }
}

@Composable
private fun CutPanel(p: PrepareState, sel: PrepItem, onDone: () -> Unit) {
    val c = Nz.colors
    var height by remember(sel.id) { mutableStateOf("%.1f".format(sel.height / 2)) }
    DrawerTitle("Cut", onDone)
    Txt("Cut ${sel.name} in two at a height above its base.", Nz.type.bodySmall, c.textMuted)
    com.nozzleitall.desktop.settings.DenseInput(height, { height = it }, "Cut height above the base (of ${"%.1f".format(sel.height)} mm)", Modifier.fillMaxWidth(), units = "mm")
    NzButton("Cut here", { height.replace(',', '.').toFloatOrNull()?.let { p.cutSelected(it); onDone() } }, Modifier.fillMaxWidth(), kind = ButtonKind.PRIMARY, enabled = p.toolBusy == null)
}

/** Orca's paint tools: what to paint (support / seam enforcers and blockers, a colour, fuzzy skin), how (brush, bucket fill, smart fill) and how big. */
@Composable
private fun PaintPanel(p: PrepareState) {
    val c = Nz.colors
    val kind = p.paintKind ?: return
    fun choice(v: String, l: String) = com.nozzleitall.desktop.settings.Choice(v, l)
    val what = when (kind) {
        PaintOps.Kind.SUPPORT, PaintOps.Kind.SEAM -> listOf(choice("1", "Enforcer"), choice("2", "Blocker"), choice("0", "Erase"))
        PaintOps.Kind.FUZZY -> listOf(choice("1", "Fuzzy skin"), choice("0", "Erase"))
        PaintOps.Kind.COLOUR -> p.allSlots().map { (id, label) -> choice(id.toString(), "$id · $label") } + choice("0", "Erase")
    }
    DrawerTitle("Paint", { p.stopPainting() })
    Txt("Drag on the model to paint. Alt-drag orbits, Shift-drag pans.", Nz.type.bodySmall, c.textMuted)
    com.nozzleitall.desktop.settings.DenseSelect("Paint", PaintOps.Kind.values().map { choice(it.name, it.label) }, kind.name, Modifier.fillMaxWidth()) { v ->
        val k = PaintOps.Kind.valueOf(v); p.paintKind = k; p.paintState = if (k == PaintOps.Kind.COLOUR) (p.allSlots().firstOrNull()?.first ?: 1) else 1 }
    com.nozzleitall.desktop.settings.DenseSelect("What", what, p.paintState.toString(), Modifier.fillMaxWidth()) { v -> v.toIntOrNull()?.let { p.paintState = it } }
    com.nozzleitall.desktop.settings.DenseSelect("Tool", PaintOps.Mode.values().map { choice(it.name, it.label) }, p.paintMode.name, Modifier.fillMaxWidth()) { v -> p.paintMode = PaintOps.Mode.valueOf(v) }
    if (p.paintMode == PaintOps.Mode.BRUSH) {
        var radius by remember(p.paintRadius) { mutableStateOf("%.1f".format(p.paintRadius).removeSuffix(".0")) }
        com.nozzleitall.desktop.settings.DenseInput(radius, { radius = it; it.replace(',', '.').toFloatOrNull()?.takeIf { r -> r in 0.2f..40f }?.let { r -> p.paintRadius = r } }, "Brush radius", Modifier.fillMaxWidth(), units = "mm")
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
        NzButton("Undo", { p.undoPaint() }, kind = ButtonKind.SECONDARY, enabled = p.canUndoPaint && !p.paintBusy)
        NzButton("Clear ${kind.label.lowercase()}", { p.clearPaint(kind) }, kind = ButtonKind.SECONDARY, enabled = !p.paintBusy, testTag = "paint-clear")
        NzButton("Done", { p.stopPainting() }, kind = ButtonKind.PRIMARY, testTag = "paint-done")
        p.takeIf { it.paintBusy }?.let { Txt("Painting…", Nz.type.bodySmall, c.accent) }
    }
}

/**
 * AI auto-paint, in the steps Orca's dialog has: choose how to ask and add a hint, look at exactly the views that will be sent,
 * send them, then keep or drop what comes back. Nothing leaves the computer until Send.
 */
@Composable
private fun AutoPaintPanel(p: PrepareState, onDone: () -> Unit) {
    val c = Nz.colors
    var s by remember { mutableStateOf(p.autoPaintSettings) }
    var hint by remember { mutableStateOf("") }
    var showReferenceViews by remember { mutableStateOf(false) }
    fun update(n: AutoPaint.Settings) { s = n; p.saveAutoPaintSettings(n) }
    val prepared = p.aiPrepared
    var correctionRegion by remember(prepared) { mutableStateOf(0) }
    val answer = p.aiAnswer
    fun close() { p.aiDiscard(); onDone() }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        DrawerTitle("AI auto-paint", ::close)
        if (prepared == null) {
            Txt("The engine finds geometric regions, not guaranteed semantic parts. Review the images before sending; inspect and correct the painted draft before applying.", Nz.type.bodySmall, c.textMuted)
            if (p.selectedItems().singleOrNull()?.mesh?.isPainted == true) Banner("This model already has colour regions. AI can replace their intentional boundaries. Compare the original and use Keep original paint wherever needed.", BannerKind.WARNING)
            com.nozzleitall.desktop.settings.DenseSelect("Ask through", listOf(com.nozzleitall.desktop.settings.Choice("command", "A command on this computer"),
                com.nozzleitall.desktop.settings.Choice("server", "An OpenAI-compatible server")), s.kind, Modifier.fillMaxWidth()) { update(s.copy(kind = it)) }
            if (s.kind == "command") {
                com.nozzleitall.desktop.settings.DenseInput(s.command, { update(s.copy(command = it)) }, "Command (reads the question on stdin; {dir} is the folder with the views)", Modifier.fillMaxWidth(), placeholder = AutoPaint.DEFAULT_COMMAND)
            } else {
                com.nozzleitall.desktop.settings.DenseInput(s.baseUrl, { update(s.copy(baseUrl = it)) }, "Server address", Modifier.fillMaxWidth(), placeholder = "http://localhost:11434/v1")
                com.nozzleitall.desktop.settings.DenseInput(s.model, { update(s.copy(model = it)) }, "Model (must accept images)", Modifier.fillMaxWidth())
                com.nozzleitall.desktop.settings.DenseInput(s.apiKey, { update(s.copy(apiKey = it)) }, "API key (blank for a local server)", Modifier.fillMaxWidth())
            }
            com.nozzleitall.desktop.settings.DenseInput(hint, { hint = it }, "Hint", Modifier.fillMaxWidth(), placeholder = "Hint (optional), e.g. a goldfish, orange body, black eyes")
            NzButton("Show what will be sent", { p.aiPrepare(hint) }, Modifier.fillMaxWidth(), kind = ButtonKind.PRIMARY, enabled = p.toolBusy == null && s.provider != null, testTag = "autopaint-run")
        } else {
            Txt(if (answer == null) "These images, region descriptions, your hint and filament list will be sent." else "Draft preview only — your saved model is unchanged. Orbit the plate to inspect every side, including underneath.", Nz.type.bodySmall, c.textMuted)
            val images = remember(prepared) { prepared.seg.views.mapNotNull { v -> runCatching { v.name to org.jetbrains.skia.Image.makeFromEncoded(File(v.path).readBytes()).toComposeImageBitmap() }.getOrNull() } }
            if (answer != null) NzButton(if (showReferenceViews) "Hide numbered reference views" else "Show numbered reference views", { showReferenceViews = !showReferenceViews }, Modifier.fillMaxWidth(), kind = ButtonKind.QUIET)
            if (answer == null || showReferenceViews) images.chunked(3).forEach { row ->
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    row.forEach { (name, bmp) ->
                        Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                            androidx.compose.foundation.Image(bmp, name, Modifier.fillMaxWidth().aspectRatio(1f).clip(RoundedCornerShape(6.dp)))
                            Txt(name, Nz.type.bodySmall, c.textMuted)
                        }
                    }
                    repeat(3 - row.size) { Spacer(Modifier.weight(1f)) }
                }
            }
            Txt("${prepared.seg.segmentCount} parts · ${s.command.takeIf { s.kind == "command" } ?: s.baseUrl}", Nz.type.bodySmall, c.textMuted, maxLines = 1)
            if (answer == null) {
                NzButton("Send these ${images.size} images", { p.aiSend() }, Modifier.fillMaxWidth(), kind = ButtonKind.PRIMARY, enabled = p.toolBusy == null, testTag = "autopaint-send")
                NzButton("Back", { p.aiDiscard() }, Modifier.fillMaxWidth(), kind = ButtonKind.QUIET, enabled = p.toolBusy == null)
            } else {
                if (p.aiPreviewMesh != null) Banner("${answer.faces().count { it > 0 }} of ${answer.faceRegions.size} faces assigned. Inspect the draft on the plate.", BannerKind.SUCCESS)
                else {
                    Banner(if (p.toolBusy != null) "Building the painted draft…" else "The painted draft could not be built. Nothing can be applied until Retry succeeds.", BannerKind.WARNING)
                    NzButton("Retry draft preview", { p.aiRetryPreview() }, Modifier.fillMaxWidth(), enabled = p.toolBusy == null, kind = ButtonKind.SECONDARY)
                }
                NzButton(if (p.aiShowOriginal) "Show painted draft" else "Compare with original", { p.aiShowOriginal = !p.aiShowOriginal }, Modifier.fillMaxWidth(), kind = ButtonKind.SECONDARY, enabled = p.aiPreviewMesh != null && p.toolBusy == null)
                NzButton("Keep all original paint", { p.aiKeepOriginal() }, Modifier.fillMaxWidth(), kind = ButtonKind.QUIET, enabled = p.toolBusy == null)
                NzButton(if (p.aiCleanBoundaries) "Boundary cleanup: on" else "Boundary cleanup: off", { p.aiSetCleanup(!p.aiCleanBoundaries) }, Modifier.fillMaxWidth(), kind = ButtonKind.SECONDARY, enabled = p.toolBusy == null)
                Txt("Optional tip smoothing on exact shared edges; may make no changes. Preserves small details and sharp creases. ${p.aiCleanedFaces} faces adjusted. Cannot repair semantic segmentation.", Nz.type.bodySmall, c.textMuted)
                Txt("Correct regions (numbers match the images)", Nz.type.label)
                val choices = listOf(com.nozzleitall.desktop.settings.Choice("0", "Keep original paint")) + prepared.filaments.map { f ->
                    com.nozzleitall.desktop.settings.Choice(f.index.toString(), "Slot ${f.index} · ${f.name.ifBlank { f.type }} · ${f.colorHex}")
                }
                com.nozzleitall.desktop.settings.DenseSelect("Region", answer.slots.indices.map { region ->
                    com.nozzleitall.desktop.settings.Choice(region.toString(), "Region $region")
                }, correctionRegion.toString(), Modifier.fillMaxWidth()) { correctionRegion = it.toInt() }
                val correctionSlot = answer.slots.getOrElse(correctionRegion) { 0 }
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    val filament = prepared.filaments.firstOrNull { it.index == correctionSlot }
                    Box(Modifier.size(18.dp).background(parseHex(filament?.colorHex) ?: c.surfaceRaised, RoundedCornerShape(3.dp)).border(1.dp, c.line, RoundedCornerShape(3.dp)))
                    com.nozzleitall.desktop.settings.DenseSelect("Paint region $correctionRegion with", choices, correctionSlot.toString(), Modifier.weight(1f), enabled = p.toolBusy == null) { p.aiCorrect(correctionRegion, it.toInt()) }
                }
                NzButton("Reset region corrections", { p.aiResetCorrections() }, Modifier.fillMaxWidth(), kind = ButtonKind.QUIET, enabled = p.toolBusy == null)
                val noChanges = answer.slots.all { it == 0 }
                if (noChanges) Txt("No paint changes. Your original model will stay unchanged.", Nz.type.bodySmall, c.textMuted)
                NzButton(if (noChanges) "Done — keep original" else "Apply as paint", { p.aiApply(); onDone() }, Modifier.fillMaxWidth(), kind = ButtonKind.PRIMARY, enabled = p.toolBusy == null && p.aiPreviewMesh != null, testTag = "autopaint-apply")
                NzButton("Discard", { p.aiDiscard() }, Modifier.fillMaxWidth(), kind = ButtonKind.QUIET)
            }
        }
    }
}

@Composable
private fun ObjectRow(label: String, content: @Composable () -> Unit) = Row(Modifier.fillMaxWidth().height(32.dp), verticalAlignment = Alignment.CenterVertically) {
    Txt(label, Nz.type.bodySmall, Nz.colors.textMuted, modifier = Modifier.weight(1f)); content()
}

@Composable
private fun ObjectNumber(units: String, value: Float, onValue: (Float) -> Unit) {
    var text by remember(value) { mutableStateOf("%.1f".format(value).removeSuffix(".0")) }
    com.nozzleitall.desktop.settings.DenseInput(text, { t -> text = t; t.replace(',', '.').toFloatOrNull()?.let(onValue) }, units, Modifier.width(80.dp), units = units)
}

/** Group numeric edits commit once, so typing speed never changes the Undo boundary. */
@Composable
private fun GroupNumber(units: String, value: Float, positive: Boolean = false, onCommit: (Float) -> Unit) {
    var text by remember(value) { mutableStateOf(groupNumberDisplay(value)) }
    var focused by remember { mutableStateOf(false) }
    var cancelled by remember { mutableStateOf(false) }
    val focus = androidx.compose.ui.platform.LocalFocusManager.current
    com.nozzleitall.desktop.settings.DenseInput(text, { text = it }, units,
        Modifier.width(80.dp).onFocusChanged { state ->
            if (focused && !state.hasFocus && !cancelled) {
                val parsed = groupNumberCommit(text, value, positive)
                if (parsed != null) onCommit(parsed)
                else text = groupNumberDisplay(value)
            }
            focused = state.hasFocus
            if (focused) cancelled = false
        }.onPreviewKeyEvent { e ->
            if (e.type != KeyEventType.KeyDown) false
            else when (e.key) {
                Key.Enter -> { focus.clearFocus(); true }
                Key.Escape -> { cancelled = true; text = groupNumberDisplay(value); focus.clearFocus(); true }
                else -> false
            }
        }, units = units)
}

@Composable
private fun NumberField(label: String, value: Float, onValue: (Float) -> Unit) {
    var text by remember(value) { mutableStateOf("%.1f".format(value).removeSuffix(".0")) }
    Field(label, text, { t -> text = t; t.replace(',', '.').toFloatOrNull()?.let(onValue) }, Modifier.width(84.dp))
}

@Composable
private fun SendPanel(state: AppState) {
    val p = state.prepare
    val c = Nz.colors
    val scope = state.scope
    val entry = p.printer() ?: run { Txt("No printer chosen: export the file and send it yourself, or choose a printer in the bar above.", Nz.type.bodySmall, c.textMuted); return }
    val caps = entry.capabilities.value ?: run { Txt("Connecting to ${entry.config.identity.displayName}…", Nz.type.bodySmall, c.textMuted); return }
    val flow = rememberActionFlow(entry)
    var uploaded by remember(p.slice, entry.config.identity.id) { mutableStateOf<String?>(null) }
    var queuedThisSlice by remember(p.slice, entry.config.identity.id) { mutableStateOf(false) }
    var problem by remember(p.slice, entry.config.identity.id) { mutableStateOf<String?>(null) }
    val done = p.slice as? SliceState.Done ?: return
    var preparedDigest by remember(done) { mutableStateOf<String?>(null) }
    var digestChecked by remember(done) { mutableStateOf(false) }
    LaunchedEffect(done) {
        preparedDigest = withContext(kotlinx.coroutines.Dispatchers.IO) {
            try { digestPreparedFile(done.result.gcode) }
            catch (e: kotlinx.coroutines.CancellationException) { throw e }
            catch (_: Exception) { null }
        }
        digestChecked = true
    }
    val outside = p.outOfBounds().map { it.name }
    val profileMismatch = done.targetProfileId != null && entry.config.identity.profileId != null &&
        done.targetProfileId != entry.config.identity.profileId
    val unknownProfile = done.targetProfileId != null && entry.config.identity.profileId == null
    val commandUnknown = entry.guard?.needsReconcile == true
    val sendIdentity = PreparedSendIdentity(entry.config.identity.id, preparedDigest,
        done.savedProjectId, done.savedProjectRevision, done.savedPlateId, done.targetProfileId,
        done.result.inputSha256, done.result.engineSha256,
        if (done.savedProjectId == null) p.plateIds.getOrNull(p.currentPlate) else null)
    fun sameQueued(item: com.nozzleitall.desktop.queue.QueueItem) = isSameQueuedPrint(item, sendIdentity)
    val alreadyQueued = state.fleet.queue.value.any(::sameQueued)
    val uncertainDuplicate = done.savedProjectId == null && state.fleet.queue.value.any { item ->
        item.projectId == null && item.sha256 == preparedDigest && item.printerId == sendIdentity.printerId &&
            item.targetProfileId == sendIdentity.targetProfileId && !sameQueued(item) &&
            (item.inputDigest == null || item.engineBuild == null || item.draftPlateId == null ||
                sendIdentity.inputDigest == null || sendIdentity.engineBuild == null || sendIdentity.draftPlateId == null)
    }
    var readinessReviewed by remember(done, entry.config.identity.id, outside, caps.acceptedOutputs, profileMismatch, unknownProfile) { mutableStateOf(false) }
    ActionFlowUi(flow, entry)
    problem?.let { Banner(it, BannerKind.WARNING) }
    val status = entry.status.value
    if (commandUnknown) NzButton("Check printer", { state.scope.launch(kotlinx.coroutines.Dispatchers.Main) { flow.reconcile() } }, kind = ButtonKind.SECONDARY)
    fun queueForReviewedStart() {
        if (preparedDigest == null || queuedThisSlice || state.fleet.queue.value.any(::sameQueued) ||
            p.slice !== done || p.printer() !== entry || p.outOfBounds().isNotEmpty() ||
            profileMismatch || entry.guard?.needsReconcile == true || flow.pending != null || flow.busy ||
            "gcode" !in (entry.capabilities.value?.acceptedOutputs ?: emptySet()) ||
            entry.status.value.state !in PrinterAction.StartJob("x").allowedStates) {
            problem = "The job or printer changed after review. Review the job again."
            readinessReviewed = false
            return
        }
        val toolMap = if (caps.multiMaterial && p.materials().size > 1) p.materials().map { it.toolhead ?: (it.slot - 1) } else emptyList()
        runCatching {
            state.fleet.enqueue(p.name, done.result.gcode, entry.config.identity.id, toolMap,
                done.savedProjectId, done.savedProjectRevision, done.savedPlateId,
                done.targetProfileId, done.result.engineSha256, done.result.inputSha256,
                expectedSha256 = preparedDigest, draftPlateId = sendIdentity.draftPlateId)
        }.onSuccess { queuedThisSlice = true; state.destination = Destination.JOBS }
            .onFailure { problem = "The prepared job could not be queued: ${it.message}" }
    }
    if (!readinessReviewed) {
        Txt("Review before Send", Nz.type.title)
        Txt("Printer: ${entry.config.identity.displayName} · Profile: ${done.targetProfileId ?: "not recorded"}", Nz.type.bodySmall, c.textMuted)
        Txt("Material slots: " + p.materials().joinToString { it.type ?: "unspecified" }, Nz.type.bodySmall, c.textMuted)
        if (profileMismatch) Banner("This file was sliced for ${done.targetProfileId}, but the printer reports ${entry.config.identity.profileId}. Choose a matching printer or slice again.", BannerKind.DANGER)
        if (unknownProfile) Banner("The printer did not report a profile, so compatibility cannot be verified. Check its model and loaded materials before continuing.", BannerKind.WARNING)
        if (commandUnknown) Banner("The last printer command has an unknown outcome. Check the printer before sending another file.", BannerKind.DANGER)
        if ("gcode" !in caps.acceptedOutputs) Banner("This printer cannot receive Nozzle's G-code. Export the file and use a supported printer path.", BannerKind.DANGER)
        if (status.state !in PrinterAction.StartJob("x").allowedStates) Banner("The printer is ${status.state.label.lowercase()}; wait until it is ready before sending another job.", BannerKind.WARNING)
        outside.forEach { Banner("$it is outside the selected printer's build area. Move it onto the plate before sending.", BannerKind.DANGER) }
        done.result.warnings.forEach { Banner(it, BannerKind.WARNING) }
        NzButton("Continue to Send", { readinessReviewed = true }, kind = ButtonKind.PRIMARY,
            enabled = outside.isEmpty() && !profileMismatch && !commandUnknown && "gcode" in caps.acceptedOutputs &&
                status.state in PrinterAction.StartJob("x").allowedStates, testTag = "send-readiness")
        return
    }
    if (commandUnknown) Banner("The last printer command has an unknown outcome. Check the printer before sending or starting another job.", BannerKind.DANGER)
    if (preparedDigest == null) Banner(
        if (digestChecked) "The prepared print could not be verified. Slice it again before queueing."
        else "Checking the prepared print before it can be queued.",
        if (digestChecked) BannerKind.DANGER else BannerKind.INFO)
    if (alreadyQueued) Banner("This prepared print is already waiting in Jobs for ${entry.config.identity.displayName}.", BannerKind.INFO)
    if (uncertainDuplicate) Banner("A matching prepared file is already in Jobs, but an older or incomplete draft lacks identity needed to verify whether it is this plate. Review that job before sending another copy.", BannerKind.WARNING)
    when {
        // Everything below follows what this printer's adapter reports; nothing depends on who made it.
        "gcode" !in caps.acceptedOutputs -> Banner("${entry.config.identity.displayName} needs a ${caps.acceptedOutputs.joinToString(" or ")} file, which Nozzle It All for Desktop can't make yet. Export the file and use the printer maker's own app to send it.", BannerKind.INFO)
        caps.uploadJob -> if (uploaded == null) {
            p.uploadProgress?.let { ProgressBar(it, label = "Sending to printer") }
            NzButton("Send to ${entry.config.identity.displayName}", { scope.launch(kotlinx.coroutines.Dispatchers.Main) {
                problem = null
                if (p.slice !== done || p.printer() !== entry || p.outOfBounds().isNotEmpty() ||
                    (done.targetProfileId != null && entry.config.identity.profileId != null &&
                        done.targetProfileId != entry.config.identity.profileId) || entry.guard?.needsReconcile == true) {
                    problem = "The job or printer changed after review. Review the job again."
                    readinessReviewed = false
                    return@launch
                }
                when (val r = runCatching { state.fleet.withPrinterTransfer(entry.config.identity.id) {
                    check(entry.guard?.needsReconcile != true) { "The last printer command needs checking before another transfer." }
                    p.upload(entry)
                } }
                    .getOrElse { UploadResult.Failed(it.message ?: "Transfer failed.") }) {
                    is UploadResult.Uploaded -> uploaded = r.remotePath
                    is UploadResult.Interrupted -> problem = "The transfer was interrupted: ${r.reason} The file on the printer may be incomplete. Send it again before printing."
                    is UploadResult.Failed -> problem = r.reason
                }
            } }, kind = ButtonKind.PRIMARY, icon = NzIcon.SEND, enabled = outside.isEmpty() && !profileMismatch && !commandUnknown &&
                p.uploadProgress == null && flow.pending == null && !flow.busy && status.state in PrinterAction.StartJob("x").allowedStates, testTag = "send")
        } else {
            Banner("Sent to ${entry.config.identity.displayName}. Review and Start from Jobs when the plate is clear; the queue may transfer a verified copy.", BannerKind.SUCCESS)
            if (caps.startPrint) NzButton("Review and Start in Jobs", ::queueForReviewedStart, kind = ButtonKind.PRIMARY, icon = NzIcon.PLAY,
                enabled = preparedDigest != null && !alreadyQueued && !queuedThisSlice && outside.isEmpty() && !profileMismatch && !commandUnknown &&
                    status.state in PrinterAction.StartJob("x").allowedStates && flow.pending == null && !flow.busy)
        }
        // The queue writes a durable Start hold before any upload-and-start command.
        caps.uploadAndStart -> NzButton("Review and Start in Jobs", ::queueForReviewedStart,
            kind = ButtonKind.PRIMARY, icon = NzIcon.SEND, enabled = preparedDigest != null && !alreadyQueued && !queuedThisSlice && outside.isEmpty() && !profileMismatch && !commandUnknown &&
                flow.pending == null && !flow.busy &&
                status.state in PrinterAction.UploadAndStart("", "").allowedStates, testTag = "send")
        else -> Txt("${entry.config.identity.displayName} can't receive jobs from Nozzle It All. Export the file instead.", Nz.type.bodySmall, c.textMuted)
    }
    if (caps.anyControl || caps.camera) NzButton("Watch it print", { state.openPrinter(entry.config.identity.id) }, kind = ButtonKind.QUIET, icon = NzIcon.MONITOR)
}

@Composable
fun LayerSlider(value: Int, count: Int, modifier: Modifier, onChange: (Int) -> Unit) {
    val c = Nz.colors
    var width by remember { mutableStateOf(1f) }
    Box(modifier.height(28.dp).onSizeChanged { width = it.width.toFloat().coerceAtLeast(1f) }.semantics {
        stateDescription = "Layer ${value + 1} of $count"
        setProgress { t -> onChange(t.toInt().coerceIn(0, count - 1)); true }
        progressBarRangeInfo = ProgressBarRangeInfo(value.toFloat(), 0f..(count - 1).coerceAtLeast(1).toFloat())
    }.pointerInput(count) {
        awaitPointerEventScope { while (true) { val e = awaitPointerEvent(); val ch = e.changes.firstOrNull() ?: continue
            if (ch.pressed) onChange(((ch.position.x / width) * (count - 1)).toInt().coerceIn(0, count - 1)) } }
    }, contentAlignment = Alignment.CenterStart) {
        Box(Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)).background(c.surfaceRaised))
        Box(Modifier.fillMaxWidth(if (count <= 1) 1f else value / (count - 1f)).height(6.dp).clip(RoundedCornerShape(3.dp)).background(c.accent))
    }
}

/**
 * One slot's filament: the filament profile it slices with (the printer's own library), and for a slot Nozzle keeps
 * itself, its colour from that filament's catalogue colours (or any colour). A printer that reports what's loaded
 * decides the colour and material; only the profile is chosen here.
 */
@Composable
private fun SlotEditor(p: PrepareState, slot: com.nozzleitall.project.ProjectManifest.MaterialSlot, library: List<FilamentLibrary.Entry>,
                       fromPrinter: Boolean, onDone: () -> Unit) {
    val c = Nz.colors
    val current = library.firstOrNull { it.id == slot.filamentProfile }
    Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(c.surfaceSunken).border(1.dp, c.line, RoundedCornerShape(8.dp)).padding(8.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Txt("Slot ${slot.slot}", Nz.type.label)
            Spacer(Modifier.weight(1f))
            Txt("Done", Nz.type.label, c.accent, modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable { onDone() }.padding(4.dp))
        }
        if (library.isEmpty()) Txt("This printer profile slices every slot with its own filament.", Nz.type.bodySmall, c.textMuted)
        else com.nozzleitall.desktop.settings.DenseSelect("Filament for slot ${slot.slot}",
            listOf(com.nozzleitall.desktop.settings.Choice("", "Printer default")) + library.map { com.nozzleitall.desktop.settings.Choice(it.id, it.displayName) },
            current?.id ?: "", Modifier.fillMaxWidth()) { id -> p.setSlotFilament(slot.slot, library.firstOrNull { it.id == id }) }
        if (fromPrinter) Txt("Colour and material are what the printer reports loaded.", Nz.type.bodySmall, c.textMuted)
        else {
            val swatches = current?.let { FilamentColours.forFamily(it.family) }.orEmpty()
            if (swatches.isNotEmpty()) FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                swatches.forEach { sw ->
                    val on = sw.hex.equals(slot.colorHex, true)
                    Box(Modifier.size(22.dp).clip(RoundedCornerShape(5.dp)).background(parseHex(sw.hex) ?: c.surface)
                        .border(if (on) 2.dp else 1.dp, if (on) c.accent else c.line, RoundedCornerShape(5.dp))
                        .clickable(onClickLabel = sw.name.ifBlank { sw.hex }) { p.setSlotFilament(slot.slot, current, sw.hex) }
                        .semantics { contentDescription = "${sw.name} ${sw.hex}" })
                }
            }
            var hex by remember(slot.slot, slot.colorHex) { mutableStateOf(slot.colorHex ?: "") }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Txt("Colour", Nz.type.bodySmall, c.textMuted)
                com.nozzleitall.desktop.settings.DenseInput(hex, { t -> hex = t
                    if (Regex("#?[0-9A-Fa-f]{6}").matches(t.trim())) p.setSlotFilament(slot.slot, current, "#" + t.trim().removePrefix("#").uppercase()) },
                    "Colour for slot ${slot.slot}", Modifier.width(120.dp), placeholder = "#RRGGBB")
            }
        }
    }
}
