// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import com.google.zxing.client.android.Intents
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import io.github.gotthardp.entrylens.BuildConfig
import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiState

/** The QR code scanner; its result says why it scanned nothing instead of a dialog of its own. */
private fun scanOptions(prompt: String) = ScanOptions()
    .setDesiredBarcodeFormats(ScanOptions.QR_CODE)
    .setPrompt(prompt)
    .setBeepEnabled(false)
    .setOrientationLocked(false)
    .addExtra(Intents.Scan.CHARACTER_SET, "UTF-8")
    .addExtra(Intents.Scan.SHOW_MISSING_CAMERA_PERMISSION_DIALOG, false)

/**
 * Login (android DESIGN.md Section 3.1): before the first pairing only by the QR code; then also
 * by the name and password of an administrator of the paired server.
 */
@Composable
fun LoginScreen(
    s: UiState,
    onLogin: (String, String) -> Unit,
    onScan: (String) -> Unit,
    onConfirmServer: (Boolean) -> Unit,
    onCameraDenied: () -> Unit,
    openAppSettings: () -> Unit,
) {
    val scanner = rememberLauncherForActivityResult(ScanContract()) { result ->
        val contents = result.contents
        when {
            contents != null -> onScan(contents)
            result.originalIntent?.hasExtra(Intents.Scan.MISSING_CAMERA_PERMISSION) == true -> onCameraDenied()
        }
    }
    val prompt = stringResource(R.string.login_scan_prompt)
    val scan = { scanner.launch(scanOptions(prompt)) }
    Column(Modifier.fillMaxSize()) {
        Column(
            Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(24.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp, Alignment.CenterVertically),
        ) {
            Column {
                Title(s.site)
                // Where the password goes: the name is only what the scanned code said
                if (!s.site?.name.isNullOrEmpty()) Hint(s.site.address)
            }
            if (s.site != null) {
                PasswordLogin(s.loginBusy, onLogin) { LoginError(s, openAppSettings) }
                WideButton(stringResource(R.string.login_scan), scan, enabled = !s.loginBusy)
            } else {
                LoginError(s, openAppSettings)
                WideButton(
                    stringResource(if (s.loginBusy) R.string.login_busy else R.string.login_scan), scan,
                    enabled = !s.loginBusy,
                )
            }
            Hint(stringResource(R.string.login_scan_hint))
        }
        Box(Modifier.padding(start = 24.dp, bottom = 16.dp)) {
            Hint(stringResource(R.string.login_version, BuildConfig.VERSION_NAME))
        }
    }
    if (s.confirmCode != null) ConfirmServer(s.confirmCode.site.address, onConfirmServer)
}

/** Asks before the first contact with a server; without the site's name, which the code can forge. */
@Composable
private fun ConfirmServer(address: String, onConfirm: (Boolean) -> Unit) {
    AlertDialog(
        onDismissRequest = { onConfirm(false) },
        title = { Text(stringResource(R.string.server_question)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(address, style = valueStyle())
                Hint(stringResource(R.string.server_question_hint))
            }
        },
        confirmButton = { TextButton({ onConfirm(true) }) { Text(stringResource(R.string.server_connect)) } },
        dismissButton = { TextButton({ onConfirm(false) }) { Text(stringResource(R.string.cancel)) } },
    )
}

@Composable
private fun LoginError(s: UiState, openAppSettings: () -> Unit) {
    if (s.loginError == null) return
    Column {
        Text(s.loginError.text(), color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyLarge)
        if (s.cameraDenied) TextButton(openAppSettings) { Text(stringResource(R.string.login_app_settings)) }
    }
}

/** The name and password, then [error], then the button. */
@Composable
private fun PasswordLogin(busy: Boolean, onLogin: (String, String) -> Unit, error: @Composable () -> Unit) {
    var name by rememberSaveable { mutableStateOf("") }
    var password by remember { mutableStateOf("") } // not in Android's saved state, which leaves the app
    var showPassword by rememberSaveable { mutableStateOf(false) }
    val canLogIn = !busy && name.isNotBlank() && password.isNotEmpty()
    // The keyboard must not change what is typed: no capitals, corrections or suggestions
    val plain = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false)
    OutlinedTextField(
        name, { name = it }, Modifier.fillMaxWidth(),
        label = { Text(stringResource(R.string.login_name)) }, singleLine = true, enabled = !busy,
        keyboardOptions = plain.copy(keyboardType = KeyboardType.Text, imeAction = ImeAction.Next),
    )
    OutlinedTextField(
        password, { password = it }, Modifier.fillMaxWidth(),
        label = { Text(stringResource(R.string.login_password)) }, singleLine = true, enabled = !busy,
        visualTransformation = if (showPassword) VisualTransformation.None else PasswordVisualTransformation(),
        // The keyboard's Done key logs in, as the button does
        keyboardOptions = plain.copy(keyboardType = KeyboardType.Password, imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = { if (canLogIn) onLogin(name, password) }),
        trailingIcon = {
            TextButton({ showPassword = !showPassword }) {
                Text(stringResource(if (showPassword) R.string.login_hide_password else R.string.login_show_password))
            }
        },
    )
    error()
    WideButton(
        stringResource(if (busy) R.string.login_busy else R.string.login_button), { onLogin(name, password) },
        Modifier.padding(top = 8.dp), enabled = canLogIn,
    )
}
