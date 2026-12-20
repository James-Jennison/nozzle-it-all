package com.nozzleitall.desktop.screens

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.unit.dp
import com.nozzleitall.desktop.ui.*

enum class JobStage { PREPARE, SLICE, SEND, MONITOR }

/** The selected job's visible path; changing stages never starts a printer command. */
@Composable
fun JobStageBar(current: JobStage, canSlice: Boolean, canSend: Boolean, canMonitor: Boolean,
                onPrepare: () -> Unit, onSlice: () -> Unit, onSend: () -> Unit, onMonitor: () -> Unit) {
    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 12.dp, vertical = 6.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        JobStage.entries.forEach { stage ->
            val enabled = when (stage) {
                JobStage.PREPARE -> true
                JobStage.SLICE -> canSlice
                JobStage.SEND -> canSend
                JobStage.MONITOR -> canMonitor
            }
            val label = stage.name.lowercase().replaceFirstChar(Char::uppercase)
            NzButton(if (stage == current) "$label (current)" else label, when (stage) {
                JobStage.PREPARE -> onPrepare
                JobStage.SLICE -> onSlice
                JobStage.SEND -> onSend
                JobStage.MONITOR -> onMonitor
            }, modifier = Modifier.semantics { selected = stage == current },
                kind = if (stage == current) ButtonKind.PRIMARY else ButtonKind.QUIET,
                enabled = enabled, testTag = "job-stage-${stage.name.lowercase()}")
            if (stage != JobStage.MONITOR) Txt("→", Nz.type.bodySmall, Nz.colors.textMuted)
        }
    }
}
