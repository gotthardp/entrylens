// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiState
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.net.Doorway
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.net.doorwayLabel
import io.github.gotthardp.entrylens.net.doorwayRooms
import io.github.gotthardp.entrylens.nfc.FirmwareState
import io.github.gotthardp.entrylens.nfc.NfcState
import io.github.gotthardp.entrylens.nfc.SensorTag
import io.github.gotthardp.entrylens.uiText
import io.github.gotthardp.entrylens.update.AppUpdate
import kotlinx.coroutines.delay

/** The main screen (android DESIGN.md Section 3.2). */
@Composable
fun MainScreen(
    s: UiState,
    nfc: NfcState,
    openNfcSettings: () -> Unit,
    onUpdateApp: () -> Unit,
    onChoose: (Doorway?) -> Unit,
    onConfirmReplace: (Boolean) -> Unit,
    onUpdate: () -> Unit,
    onLogout: () -> Unit,
) {
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(20.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Header(s.site, s.user, onLogout)
        if (s.appUpdate != null) AppUpdateButton(s.appUpdate, onUpdateApp)
        when {
            nfc == NfcState.MISSING -> Big(stringResource(R.string.nfc_missing))
            nfc == NfcState.OFF -> {
                Big(stringResource(R.string.nfc_off))
                WideButton(stringResource(R.string.nfc_settings), openNfcSettings)
            }
            s.reading -> {
                Big(stringResource(R.string.tap_reading))
                LinearProgressIndicator(Modifier.fillMaxWidth())
            }
            s.readError != null -> Big(s.readError.text())
            s.tag == null -> {
                Column(Modifier.padding(top = 48.dp)) {
                    Text(stringResource(R.string.tap), style = valueStyle())
                    Hint(stringResource(R.string.tap_hint))
                }
                if (s.offline) Hint(stringResource(R.string.server_unreachable, s.server), warning = true)
                if (s.serverError != null) Hint(s.serverError.text(), warning = true)
            }
            s.tag.sensor == null -> {
                Big(stringResource(R.string.tap_not_ours))
                Hint(stringResource(R.string.tap_not_ours_hint))
            }
            else -> Sensor(s, s.tag.sensor, s.tag.powered, onChoose, onUpdate)
        }
    }
    val replace = s.confirmReplace
    if (replace != null) {
        AlertDialog(
            onDismissRequest = { onConfirmReplace(false) },
            text = {
                Text(
                    stringResource(
                        R.string.doorway_replace_question, doorwayLabel(replace, s.rooms), replace.devEui.orEmpty(),
                    ),
                )
            },
            confirmButton = {
                TextButton({ onConfirmReplace(true) }) { Text(stringResource(R.string.doorway_replace)) }
            },
            dismissButton = { TextButton({ onConfirmReplace(false) }) { Text(stringResource(R.string.cancel)) } },
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class) // the list box's arrow icon
@Composable
private fun Header(site: Site?, user: String?, onLogout: () -> Unit) {
    var menu by remember { mutableStateOf(false) }
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Title(site, Modifier.weight(1f))
        Box {
            TextButton({ menu = true }) {
                Text(user ?: stringResource(R.string.menu))
                ExposedDropdownMenuDefaults.TrailingIcon(menu)
            }
            DropdownMenu(menu, { menu = false }) {
                DropdownMenuItem({ Text(stringResource(R.string.logout)) }, { menu = false; onLogout() })
            }
        }
    }
}

/** The button for a newer version of this app (Section 2), with the reason below if it failed. */
@Composable
private fun AppUpdateButton(u: AppUpdate, onUpdateApp: () -> Unit) {
    Column {
        val version = u.release.version
        when (u.percent) {
            null -> WideButton(
                stringResource(R.string.app_update, version), onUpdateApp,
                note = stringResource(R.string.app_update_note),
            )
            100 -> WideButton(
                stringResource(R.string.app_update_installing, version), {}, enabled = false,
                note = stringResource(R.string.app_update_installing_note),
            )
            else -> WideButton(
                stringResource(R.string.app_update_downloading, version), {}, enabled = false,
                note = stringResource(R.string.app_update_percent, u.percent),
            )
        }
        if (u.percent != null) {
            LinearProgressIndicator({ u.percent / 100f }, Modifier.fillMaxWidth().padding(top = 8.dp))
        }
        if (u.error != null) Hint(u.error.text(), warning = true)
    }
}

@Composable
private fun Big(text: String) {
    Text(
        text, Modifier.fillMaxWidth().padding(vertical = 48.dp),
        style = MaterialTheme.typography.headlineSmall,
    )
}

/** The [sensor] last read; [powered] is null if unknown. */
@Composable
private fun Sensor(
    s: UiState, sensor: SensorTag, powered: Boolean?, onChoose: (Doorway?) -> Unit, onUpdate: () -> Unit,
) {
    Hint(stringResource(R.string.tap_again_hint))
    Field(stringResource(R.string.sensor)) {
        Text(sensor.devEui, style = valueStyle(), fontFamily = FontFamily.Monospace)
        if (powered == false) Hint(stringResource(R.string.sensor_no_power))
    }
    Field(stringResource(R.string.doorway)) {
        DoorwayChoice(s, onChoose)
        when {
            s.offline -> Hint(stringResource(R.string.server_unreachable_retrying, s.server), warning = true)
            s.doorways != null && s.doorway == null && !s.assigning ->
                Hint(stringResource(R.string.doorway_choose))
        }
        if (s.serverError != null) Hint(s.serverError.text(), warning = true)
    }
    Field(stringResource(R.string.last_report)) {
        Text(lastReport(s).text(), style = valueStyle())
        if (!s.offline && s.doorway != null && s.doorway?.lastReport == null) {
            Hint(stringResource(R.string.last_report_none_hint))
        }
    }
    Field(stringResource(R.string.firmware)) {
        Text(
            when (val f = sensor.firmware) {
                is FirmwareState.Version -> f.version
                FirmwareState.Installing -> stringResource(R.string.firmware_installing)
                FirmwareState.NotRunning -> stringResource(R.string.firmware_not_running)
                FirmwareState.Unknown -> stringResource(R.string.unknown)
            },
            style = valueStyle(),
            color = if (sensor.firmware == FirmwareState.NotRunning) MaterialTheme.colorScheme.error
            else Color.Unspecified,
        )
        when (sensor.firmware) {
            FirmwareState.Installing -> Hint(stringResource(R.string.firmware_installing_hint))
            FirmwareState.NotRunning -> Hint(stringResource(R.string.firmware_not_running_hint), warning = true)
            FirmwareState.Unknown -> Hint(stringResource(R.string.firmware_unknown_hint))
            is FirmwareState.Version -> {}
        }
        FirmwareHint(s, sensor)
        if (s.result != null) Hint(s.result.text(), warning = s.resultWarning)
    }
    UpdateArea(s, sensor, powered != false, onUpdate)
    Field(stringResource(R.string.bootloader)) {
        Text(sensor.bootloader ?: stringResource(R.string.unknown), style = valueStyle())
    }
}

/** Why there is no Update button, when the files for it are missing. */
@Composable
private fun FirmwareHint(s: UiState, sensor: SensorTag) {
    if (sensor.firmware == FirmwareState.Installing || s.result != null && s.updated) return
    val index = s.index
    val transfer = s.transfer
    val reason = (s.downloadError ?: uiText(R.string.download_loading)).text()
    when {
        index == null -> Hint(stringResource(R.string.firmware_none, reason), warning = true)
        transfer != null && transfer.file.file !in s.downloaded ->
            Hint(stringResource(R.string.firmware_not_downloaded, transfer.version, reason), warning = true)
    }
}

/** The list box of doorways (Section 3.2.1); "Offline" without the server. */
@OptIn(ExperimentalMaterial3Api::class) // the list box's arrow icon
@Composable
private fun DoorwayChoice(s: UiState, onChoose: (Doorway?) -> Unit) {
    val doorways = s.doorways
    if (s.offline || doorways == null) {
        Text(stringResource(if (s.offline) R.string.offline else R.string.loading), style = valueStyle())
        return
    }
    var open by remember { mutableStateOf(false) }
    val sorted = doorways.sortedBy { doorwayLabel(it, s.rooms) }
    Box {
        // Shaped like a text field, as Material's list boxes are, not like a button
        OutlinedButton(
            { open = true }, Modifier.fillMaxWidth().heightIn(min = 56.dp), enabled = !s.assigning,
            shape = MaterialTheme.shapes.extraSmall,
        ) {
            Box(Modifier.weight(1f)) {
                if (s.assigning) Text(stringResource(R.string.doorway_saving), style = valueStyle())
                else DoorwayText(s.doorway, s.rooms)
            }
            ExposedDropdownMenuDefaults.TrailingIcon(open)
        }
        DropdownMenu(open, { open = false }) {
            DropdownMenuItem({ DoorwayText(null, s.rooms) }, { open = false; onChoose(null) })
            for (d in sorted) {
                DropdownMenuItem({ DoorwayText(d, s.rooms) }, { open = false; onChoose(d) })
            }
        }
    }
}

/** A doorway's rooms, "B -> A", with its note below as a hint; null: "Not assigned". */
@Composable
private fun DoorwayText(d: Doorway?, rooms: Map<Long, String>) {
    Column(Modifier.padding(vertical = 4.dp)) {
        Text(d?.let { doorwayRooms(it, rooms) } ?: stringResource(R.string.not_assigned), style = valueStyle())
        d?.note?.let { Hint(it) }
    }
}

@Composable
private fun lastReport(s: UiState): UiText {
    if (s.offline) return UiText.Plain("–") // the doorway shows "Offline"
    if (s.doorways == null) return uiText(R.string.loading)
    val d = s.doorway ?: return uiText(R.string.not_assigned)
    val at = d.lastReport ?: return uiText(R.string.last_report_none)
    var now by remember { mutableLongStateOf(System.currentTimeMillis() / 1000) }
    LaunchedEffect(at) {
        while (true) {
            now = System.currentTimeMillis() / 1000
            delay(1000)
        }
    }
    return ago(now - at)
}

fun ago(seconds: Long): UiText = when {
    seconds < 60 -> uiText(R.string.ago_seconds, maxOf(seconds, 0))
    seconds < 3600 -> uiText(R.string.ago_minutes, seconds / 60)
    seconds < 86400 -> uiText(R.string.ago_hours, seconds / 3600)
    else -> UiText.Plural(R.plurals.ago_days, (seconds / 86400).toInt())
}

/**
 * The Update button (Section 3.2.2), shown once its file is downloaded; not after an update, but
 * after a refused or cancelled upload, to try again.
 */
@Composable
private fun UpdateArea(s: UiState, sensor: SensorTag, powered: Boolean, onUpdate: () -> Unit) {
    if (s.updated) return // the tag still shows the old version until the next tap
    val transfer = s.transfer ?: return
    if (transfer.file.file !in s.downloaded) return
    val label = when {
        sensor.firmware == FirmwareState.NotRunning -> stringResource(R.string.update_install)
        transfer.reinstall -> stringResource(R.string.update_reinstall, transfer.version)
        else -> stringResource(R.string.update_to, transfer.version)
    }
    // Outlined when nothing needs installing, so it is not taken for a needed update
    WideButton(label, onUpdate, enabled = powered, outlined = transfer.reinstall)
    if (!powered) Hint(stringResource(R.string.update_needs_power), warning = true)
}
