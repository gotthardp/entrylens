// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.net.Http
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.uiText
import java.io.IOException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch

/** A newer app version on the server. */
data class AppUpdate(
    val release: AppRelease,
    /** How much is downloaded; 100 while Android installs it; null if not started. */
    val percent: Int? = null,
    /** Why the last try failed. */
    val error: UiText? = null,
)

/** The app's own update from the paired server (android DESIGN.md Section 2). */
class AppUpdater(
    private val scope: CoroutineScope,
    private val io: CoroutineDispatcher,
    private val installer: Installer,
    private val installedVersion: String,
    /** Changes the update shown, null for none, at once. */
    private val change: ((AppUpdate?) -> AppUpdate?) -> Unit,
) {
    private var job: Job? = null

    /** Looks for a newer version on [site]; the answer is dropped if not [wanted] any more. */
    fun check(http: Http, site: Site, wanted: () -> Boolean) {
        val release = try {
            AppRelease.fetch(http, site.url)
        } catch (e: IOException) {
            return // offline, as the firmware's download has shown, or a damaged index
        } ?: return
        if (!wanted()) return
        change {
            when {
                !release.isNewerThan(installedVersion) -> null
                it?.release == release -> it // perhaps in progress
                else -> AppUpdate(release)
            }
        }
    }

    /** Downloads [release] from [site] and installs it over this version, which ends the app. */
    fun start(release: AppRelease, http: Http, site: Site) {
        job?.cancel()
        if (!installer.allowed) {
            // Android's own refusal, after the download, does not say what to do
            show(null, uiText(R.string.app_update_allow))
            installer.openSetting()
            return
        }
        show(0)
        job = scope.launch(io) {
            val error = try {
                val apk = release.download(http, site.url) {
                    ensureActive()
                    show(it)
                }
                installer.install(apk, onAsk = { show(null) })
                null
            } catch (e: InstallFailed) {
                e.text
            } catch (e: DownloadFailed) {
                uiText(R.string.app_update_download_failed, e.text)
            } catch (e: IOException) {
                uiText(R.string.server_unreachable, site.label)
            }
            ensureActive()
            show(null, error)
        }
    }

    fun cancel() {
        job?.cancel()
        change { it?.copy(percent = null) }
    }

    private fun show(percent: Int?, error: UiText? = null) = change { it?.copy(percent = percent, error = error) }
}
