// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Surface
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.gotthardp.entrylens.nfc.TagReader
import io.github.gotthardp.entrylens.ui.LoginScreen
import io.github.gotthardp.entrylens.ui.MainScreen
import io.github.gotthardp.entrylens.ui.UploadScreen
import io.github.gotthardp.entrylens.ui.theme.EntrylensTheme

class MainActivity : ComponentActivity() {

    private val viewModel: AppViewModel by viewModels { AppViewModel.Factory }
    private lateinit var tagReader: TagReader

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        tagReader = TagReader(this, viewModel::onTag)
        enableEdgeToEdge()
        setContent {
            EntrylensTheme {
                Surface(Modifier.fillMaxSize()) {
                    val s by viewModel.state.collectAsStateWithLifecycle()
                    Box(Modifier.fillMaxSize().safeDrawingPadding()) {
                        when (s.screen) {
                            Screen.STARTING -> CircularProgressIndicator(Modifier.align(Alignment.Center))
                            Screen.LOGIN -> LoginScreen(
                                s,
                                onLogin = viewModel::login,
                                onScan = viewModel::scanned,
                                onConfirmServer = viewModel::confirmServer,
                                onCameraDenied = viewModel::cameraDenied,
                                openAppSettings = {
                                    startActivity(
                                        Intent(
                                            Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                                            Uri.fromParts("package", packageName, null),
                                        ),
                                    )
                                },
                            )
                            Screen.MAIN -> MainScreen(
                                s, tagReader.state,
                                openNfcSettings = { startActivity(Intent(Settings.ACTION_NFC_SETTINGS)) },
                                onUpdateApp = viewModel::updateApp,
                                onChoose = viewModel::choose,
                                onConfirmReplace = viewModel::confirmReplace,
                                onUpdate = viewModel::startUpload,
                                onLogout = viewModel::logout,
                            )
                            Screen.UPLOAD -> UploadScreen(s.site, s.upload, viewModel::cancelUpload)
                        }
                    }
                }
            }
        }
    }

    override fun onResume() {
        super.onResume()
        tagReader.resume()
    }

    override fun onPause() {
        super.onPause()
        tagReader.pause()
    }
}
