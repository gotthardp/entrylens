// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import android.app.Application
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider.AndroidViewModelFactory.Companion.APPLICATION_KEY
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import io.github.gotthardp.entrylens.net.BadCode
import io.github.gotthardp.entrylens.net.Doorway
import io.github.gotthardp.entrylens.net.Http
import io.github.gotthardp.entrylens.net.LoginCode
import io.github.gotthardp.entrylens.net.Server
import io.github.gotthardp.entrylens.net.ServerError
import io.github.gotthardp.entrylens.net.Session
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.net.Throttled
import io.github.gotthardp.entrylens.net.Unauthorized
import io.github.gotthardp.entrylens.net.UrlHttp
import io.github.gotthardp.entrylens.nfc.NearTag
import io.github.gotthardp.entrylens.nfc.SensorTag
import io.github.gotthardp.entrylens.nfc.St25dv
import io.github.gotthardp.entrylens.update.AppInstaller
import io.github.gotthardp.entrylens.update.AppUpdater
import io.github.gotthardp.entrylens.update.DownloadFailed
import io.github.gotthardp.entrylens.update.FirmwareDownloads
import io.github.gotthardp.entrylens.update.Installer
import io.github.gotthardp.entrylens.update.UploadEnd
import io.github.gotthardp.entrylens.update.Uploader
import java.io.File
import java.io.IOException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

/**
 * The app's state and work: login, the tap (tag, doorways, firmware index), the doorway assignment
 * and the downloads; the firmware upload is the [Uploader]'s and the app's own update the
 * [AppUpdater]'s.
 *
 * NFC and the network run on [io]. What moves between the screens (login, logout, a tap, the start
 * of an upload) runs on the main thread, so that these cannot overtake each other.
 */
class AppViewModel(
    private val store: SessionStore,
    private val firmwareDir: File,
    installer: Installer,
    /** HTTP to a server's address, with a session cookie or without. */
    private val http: (url: String, cookie: () -> String?) -> Http,
    private val io: CoroutineDispatcher,
) : ViewModel() {

    private val _state = MutableStateFlow(UiState())
    val state: StateFlow<UiState> = _state.asStateFlow()

    /**
     * What talks to the paired server; a new one after each login. It keeps its own [cookie], as a
     * request still under way after a login to another server must not send that server's.
     */
    private inner class Pairing(val site: Site, cookie: String?) {
        val server = Server(site.url, http(site.url) { cookie })

        /** For the downloads, which need no session. */
        val downloadHttp = http(site.url) { null }

        /** Each server's files are apart, so those of an earlier one are never sent to a sensor. */
        val dir = File(firmwareDir, site.address.replace(Regex("[^A-Za-z0-9.-]"), "_"))
        val downloads = FirmwareDownloads(dir, downloadHttp, site.url)
    }

    /** null before the first pairing. */
    @Volatile
    private var pairing: Pairing? = null

    /** The last tag Android reported; a connection to an earlier one gives up. */
    @Volatile
    private var lastTag: NearTag? = null

    /** The sensor whose last update failed, null after a new start: its reason stays shown. */
    @Volatile
    private var failedUid: ByteArray? = null

    /** Held while connected to a tag: one connection at a time. */
    private val connection = Mutex()

    private val uploader = Uploader(
        viewModelScope, io, connection,
        lastTag = { lastTag },
        fullImage = { _state.value.index?.full?.let { pairing?.downloads?.read(it) } },
        show = { upload -> _state.update { it.copy(upload = upload) } },
        ended = ::uploadEnded,
    )

    private val appUpdater = AppUpdater(
        viewModelScope, io, installer, BuildConfig.VERSION_NAME,
        change = { f -> _state.update { it.copy(appUpdate = f(it.appUpdate)) } },
    )

    /** Reads the sensor, then keeps what its screen gets from the network fresh until the next tap. */
    private var tapJob: Job? = null

    init {
        val paired = store.site?.let { Pairing(it, store.cookie) }
        pairing = paired
        _state.update { it.copy(site = paired?.site, index = paired?.downloads?.cached()) }
        updateDownloaded()
        if (paired == null || store.cookie == null) {
            _state.update { it.copy(screen = Screen.LOGIN) }
        } else {
            viewModelScope.launch(io) { resume(paired) }
        }
    }

    /**
     * Continues the stored session at the app's start; also while the server cannot be asked, as the
     * tag and the downloaded files still work.
     */
    private suspend fun resume(paired: Pairing) {
        val session = try {
            paired.server.session()
        } catch (e: Unauthorized) {
            return endSession()
        } catch (e: ServerError) {
            return showMain { it.copy(serverError = e.text) }
        } catch (e: IOException) {
            return showMain { it.copy(offline = true) }
        }
        if (!session.admin) return endSession()
        showMain { it.copy(user = session.name) }
        refreshDownloads()
    }

    private suspend fun showMain(change: (UiState) -> UiState) = withContext(Dispatchers.Main.immediate) {
        _state.update { change(it).copy(screen = Screen.MAIN) }
    }

    // --- Login ---------------------------------------------------------------------------------

    /** Logs in to the paired server. */
    fun login(name: String, password: String) {
        val site = pairing?.site ?: return
        logIn(site) { it.login(name.trim(), password) }
    }

    /**
     * The scanned QR code: pairs the app with its server and logs in. Anyone can make a code, so a
     * server other than the paired one is contacted only after the user has confirmed its address.
     */
    fun scanned(text: String) {
        val code = try {
            LoginCode.parse(text, allowHttp = BuildConfig.DEBUG)
        } catch (e: BadCode) {
            _state.update { it.copy(loginError = e.text, cameraDenied = false) }
            return
        }
        if (code.site.url != pairing?.site?.url) {
            _state.update { it.copy(confirmCode = code, loginError = null, cameraDenied = false) }
            return
        }
        logIn(code)
    }

    fun confirmServer(connect: Boolean) {
        val code = _state.value.confirmCode ?: return
        _state.update { it.copy(confirmCode = null) }
        if (connect) logIn(code)
    }

    private fun logIn(code: LoginCode) = logIn(code.site) { it.loginWithCode(code.code) }

    fun cameraDenied() {
        _state.update { it.copy(loginError = uiText(R.string.login_needs_camera), cameraDenied = true) }
    }

    /** Logs in to [site] with [request]; only when that succeeds is anything stored. */
    private fun logIn(site: Site, request: (Server) -> Pair<Session, String>) {
        if (_state.value.loginBusy) return
        _state.update { it.copy(loginBusy = true, loginError = null, cameraDenied = false) }
        viewModelScope.launch(io) {
            val error = try {
                val (session, cookie) = request(Server(site.url, http(site.url) { null }))
                if (session.admin) {
                    pair(site, session, cookie)
                    refreshDownloads()
                    return@launch
                }
                endOnServer(site, cookie)
                uiText(R.string.login_needs_admin)
            } catch (e: Throttled) {
                e.retryAfter?.let { uiText(R.string.login_throttled_seconds, it) } ?: uiText(R.string.login_throttled)
            } catch (e: ServerError) {
                e.text
            } catch (e: IOException) {
                uiText(R.string.server_unreachable, site.label)
            }
            _state.update { it.copy(loginBusy = false, loginError = error) }
        }
    }

    /** Stores the server and the session, and drops the firmware of any other server. */
    private suspend fun pair(site: Site, session: Session, cookie: String) {
        val new = Pairing(site, cookie)
        val index = new.downloads.cached()
        withContext(Dispatchers.Main.immediate) {
            store.logIn(site, cookie)
            pairing = new
            _state.update { UiState(screen = Screen.MAIN, site = site, user = session.name, index = index) }
        }
        firmwareDir.listFiles()?.filter { it != new.dir }?.forEach { it.deleteRecursively() }
        updateDownloaded()
    }

    /** Logs out at once; the server is told after that, if it can be reached. */
    fun logout() {
        val site = pairing?.site
        val cookie = store.cookie
        viewModelScope.launch {
            endSession()
            if (site != null && cookie != null) withContext(io) { endOnServer(site, cookie) }
        }
    }

    private fun endOnServer(site: Site, cookie: String) = Server(site.url, http(site.url) { cookie }).logout()

    /** Whether the login of [p] still holds: the user has not logged out or in again meanwhile. */
    private fun loggedIn(p: Pairing) = pairing === p && store.cookie != null

    /** The server no longer accepts the session of [p]; nothing if it was given up meanwhile. */
    private suspend fun sessionLost(p: Pairing) {
        if (!loggedIn(p)) return
        endSession(uiText(R.string.login_session_ended))
    }

    /** Back to the login screen, the session cookie gone and everything in progress stopped. */
    private suspend fun endSession(error: UiText? = null) {
        withContext(Dispatchers.Main.immediate) {
            uploader.cancel()
            appUpdater.cancel()
            store.logOut()
            _state.update {
                UiState(
                    screen = Screen.LOGIN, site = it.site, loginError = error, index = it.index,
                    downloaded = it.downloaded,
                )
            }
            tapJob?.cancel() // last, as it may be what has found the session ended
        }
    }

    // --- The tap -------------------------------------------------------------------------------

    /** Called on a binder thread by NFC reader mode. */
    fun onTag(tag: NearTag) {
        lastTag = tag // at once, for a connection to the earlier one
        viewModelScope.launch {
            when (_state.value.screen) {
                Screen.MAIN -> read(tag)
                Screen.UPLOAD -> uploader.onTag(tag)
                else -> {}
            }
        }
    }

    private fun read(tag: NearTag) {
        // What the last tap showed goes: this may be another sensor, and the server's state may
        // have changed since. Only why this sensor's update failed stays: Android often reports the
        // tag again right after a failure, before the reason could be read.
        val failed = failedUid.contentEquals(tag.uid)
        _state.update {
            it.copy(
                reading = true, readError = null, tag = null, doorways = null,
                result = if (failed) it.result else null, updated = false,
                resultWarning = failed && it.resultWarning, serverError = null, confirmReplace = null,
            )
        }
        tapJob?.cancel()
        tapJob = viewModelScope.launch(io) {
            val view = readTag(tag)
            ensureActive() // else a newer tap is being read
            _state.update {
                if (view == null) it.copy(reading = false, readError = uiText(R.string.tap_failed))
                else it.copy(reading = false, tag = view)
            }
            if (view?.sensor != null) {
                refreshServer()
                refreshDownloads()
                keepRefreshing()
            }
        }
    }

    /**
     * While the sensor is shown: its doorway and last report, so a first report or a lost connection
     * shows without another tap; and the firmware files while one is missing. In the background, where
     * no screen collects the state, it waits.
     */
    private suspend fun keepRefreshing() {
        while (true) {
            delay(REFRESH_MS)
            _state.subscriptionCount.first { it > 0 }
            val s = _state.value
            if (s.assigning || s.confirmReplace != null) continue
            refreshServer()
            val missing = s.index == null || s.transfer?.let { it.file.file !in s.downloaded } == true
            if (missing) refreshDownloads()
        }
    }

    /** Reads the tag memory and the power state; null if the phone left too soon. */
    private suspend fun readTag(tag: NearTag): TagView? = connection.withLock {
        try {
            tag.open({ lastTag !== tag }).use { open ->
                val sensor = SensorTag.parse(open.readUserMemory())
                val powered = if (sensor == null) null else try {
                    open.energyHarvestingControl() and St25dv.VCC_ON != 0
                } catch (e: IOException) {
                    null
                }
                TagView(tag.uid, sensor, powered)
            }
        } catch (e: IOException) {
            null
        }
    }

    // --- Server --------------------------------------------------------------------------------

    /**
     * Loads the rooms and doorways. An answer that comes after the caller was cancelled or after
     * a logout or another login is dropped, a refusal too: it is not about what the app shows now.
     */
    private suspend fun refreshServer() {
        val p = pairing ?: return
        val context = currentCoroutineContext()
        fun current() = context.isActive && loggedIn(p)
        try {
            val rooms = p.server.rooms().associate { it.id to it.name }
            val doorways = p.server.doorways()
            if (current()) _state.update { it.copy(rooms = rooms, doorways = doorways, offline = false) }
        } catch (e: Unauthorized) {
            if (current()) sessionLost(p)
        } catch (e: ServerError) {
            if (current()) _state.update { it.copy(serverError = e.text, offline = false) }
        } catch (e: IOException) {
            if (current()) _state.update { it.copy(offline = true) }
        }
    }

    /** The user chose [target] in the list box (null: "Not assigned"). */
    fun choose(target: Doorway?) {
        val s = _state.value
        if (s.tag?.sensor == null || s.assigning || target?.id == s.doorway?.id) return
        if (target?.devEui != null) {
            _state.update { it.copy(confirmReplace = target) }
            return
        }
        assign(target)
    }

    fun confirmReplace(replace: Boolean) {
        val target = _state.value.confirmReplace ?: return
        _state.update { it.copy(confirmReplace = null) }
        if (replace) assign(target)
    }

    /** Clears the sensor's old doorway, then sets [target]'s DevEUI; shows the server's state after. */
    private fun assign(target: Doorway?) {
        val s = _state.value
        val devEui = s.tag?.sensor?.devEui ?: return
        val current = s.doorway
        val p = pairing ?: return
        _state.update { it.copy(assigning = true, serverError = null) }
        viewModelScope.launch(io) {
            val error = try {
                if (current != null) p.server.setDevEui(current, null)
                if (target != null) p.server.setDevEui(target, devEui)
                null
            } catch (e: Unauthorized) {
                return@launch sessionLost(p)
            } catch (e: ServerError) {
                e.text
            } catch (e: IOException) {
                uiText(R.string.server_unreachable, s.server)
            }
            if (!loggedIn(p)) return@launch
            _state.update { it.copy(serverError = error) }
            refreshServer()
            _state.update { it.copy(assigning = false) }
        }
    }

    // --- Downloads -----------------------------------------------------------------------------

    private fun refreshDownloads() {
        val p = pairing ?: return
        refreshFirmware(p)
        appUpdater.check(p.downloadHttp, p.site) { pairing === p }
    }

    /** What is cached stays usable when the download fails; a new login meanwhile starts its own. */
    private fun refreshFirmware(p: Pairing) {
        val (index, error) = try {
            p.downloads.refresh() to null
        } catch (e: DownloadFailed) {
            null to uiText(R.string.download_failed_on, e.text, p.site.label)
        } catch (e: IOException) {
            null to uiText(R.string.download_unreachable, p.site.label)
        }
        if (pairing !== p) return
        _state.update { it.copy(index = index ?: it.index, downloadError = error) }
        updateDownloaded()
    }

    private fun updateDownloaded() {
        val index = _state.value.index ?: return
        val downloads = pairing?.downloads ?: return
        _state.update { s -> s.copy(downloaded = index.files.filter(downloads::has).map { it.file }.toSet()) }
    }

    /** Downloads the app's new version and installs it over this one, which ends the app. */
    fun updateApp() {
        val p = pairing ?: return
        val release = _state.value.appUpdate?.release ?: return
        appUpdater.start(release, p.downloadHttp, p.site)
    }

    // --- Upload --------------------------------------------------------------------------------

    fun startUpload() {
        val s = _state.value
        if (s.screen != Screen.MAIN) return
        val tag = s.tag ?: return
        val transfer = s.transfer ?: return
        val downloads = pairing?.downloads ?: return
        val patch = downloads.read(transfer.file)
        if (patch == null) {
            _state.update { it.copy(result = uiText(R.string.update_file_damaged), resultWarning = true) }
            downloads.delete(transfer.file)
            viewModelScope.launch(io) { refreshDownloads() }
            return
        }
        failedUid = null
        tapJob?.cancel()
        appUpdater.cancel() // it would end the app during the upload
        _state.update {
            it.copy(screen = Screen.UPLOAD, result = null, resultWarning = false)
        }
        uploader.start(transfer, patch, tag.uid)
    }

    fun cancelUpload() {
        if (uploader.cancel()) showSensor(uiText(R.string.upload_cancelled), warning = false)
    }

    private fun uploadEnded(end: UploadEnd) {
        failedUid = if (end.updated) null else end.uid
        showSensor(end.result, warning = !end.updated, updated = end.updated)
    }

    /** Back from the upload, with its [result]. */
    private fun showSensor(result: UiText, warning: Boolean, updated: Boolean = false) {
        _state.update {
            it.copy(screen = Screen.MAIN, upload = null, result = result, resultWarning = warning, updated = updated)
        }
        viewModelScope.launch {
            // Unless the phone was held to the sensor again meanwhile
            if (_state.value.screen == Screen.MAIN && tapJob?.isActive != true) {
                tapJob = viewModelScope.launch(io) {
                    refreshServer()
                    keepRefreshing()
                }
            }
        }
    }

    companion object {
        private const val REFRESH_MS = 10_000L

        val Factory = viewModelFactory {
            initializer {
                val app: Application = checkNotNull(this[APPLICATION_KEY])
                AppViewModel(
                    PreferencesSessionStore(app), File(app.filesDir, "firmware"), AppInstaller(app),
                    ::UrlHttp, Dispatchers.IO,
                )
            }
        }
    }
}
