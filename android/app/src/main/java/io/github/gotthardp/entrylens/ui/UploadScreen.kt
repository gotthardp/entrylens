// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.gotthardp.entrylens.BuildConfig
import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.update.UploadView

/** The upload screen (android DESIGN.md Section 3.3); the screen stays on. */
@Composable
fun UploadScreen(site: Site?, u: UploadView?, onCancel: () -> Unit) {
    val view = LocalView.current
    DisposableEffect(Unit) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }
    BackHandler(onBack = onCancel)
    // Laid out like the main screen: the title, then fields with hints
    Column(
        Modifier.fillMaxSize().padding(20.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Title(site)
        Field(stringResource(R.string.firmware)) {
            Text(
                when {
                    u == null -> ""
                    u.reinstall -> stringResource(R.string.upload_reinstalling, u.version)
                    else -> stringResource(R.string.upload_updating, u.version)
                },
                style = valueStyle(),
            )
            if (u?.full == true && !u.reinstall) Hint(stringResource(R.string.upload_full_hint))
        }
        if (u != null) {
            Field(stringResource(R.string.upload_status)) {
                Text(u.status.text(), style = valueStyle())
                Hint(stringResource(R.string.upload_status_hint))
            }
            Field(stringResource(R.string.upload_sent)) {
                LinearProgressIndicator(
                    progress = { if (u.total > 0) u.sent.toFloat() / u.total else 0f },
                    Modifier.fillMaxWidth().padding(vertical = 8.dp).heightIn(min = 8.dp),
                )
                Text(
                    stringResource(R.string.upload_sent_kb, u.sent / 1024, (u.total + 1023) / 1024),
                    style = valueStyle(),
                )
                if (u.kbPerSecond > 0) {
                    Hint(
                        if (u.secondsLeft != null) {
                            stringResource(R.string.upload_rate_left, u.kbPerSecond, u.secondsLeft)
                        } else {
                            stringResource(R.string.upload_rate, u.kbPerSecond)
                        },
                    )
                }
                if (BuildConfig.DEBUG) {
                    Hint("Checks ${u.stats.checks}, refused ${u.stats.refused}, resent ${u.stats.resends}")
                }
            }
        }
        WideButton(stringResource(R.string.cancel), onCancel, outlined = true)
    }
}
