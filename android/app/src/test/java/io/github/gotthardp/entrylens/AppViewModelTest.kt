// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import androidx.lifecycle.viewModelScope
import io.github.gotthardp.entrylens.net.FakeHttp
import io.github.gotthardp.entrylens.net.HttpResponse
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.net.ok
import io.github.gotthardp.entrylens.nfc.FakeTag
import io.github.gotthardp.entrylens.nfc.Mailbox
import io.github.gotthardp.entrylens.nfc.tagMemory
import io.github.gotthardp.entrylens.nfc.tagRecord
import io.github.gotthardp.entrylens.update.FakeSensor
import io.github.gotthardp.entrylens.update.Installer
import io.github.gotthardp.entrylens.update.sha256
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runCurrent
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

private class FakeStore(override var site: Site? = null, override var cookie: String? = null) : SessionStore {
    override fun logIn(site: Site, cookie: String) {
        this.site = site
        this.cookie = cookie
    }

    override fun logOut() {
        cookie = null
    }
}

private class FakeInstaller : Installer {
    override var allowed = true
    var settingOpened = false
    var installed: ByteArray? = null

    override fun openSetting() {
        settingOpened = true
    }

    override suspend fun install(apk: ByteArray, onAsk: () -> Unit) {
        installed = apk
    }
}

@OptIn(ExperimentalCoroutinesApi::class)
class AppViewModelTest {
    @get:Rule
    val folder = TemporaryFolder()

    private val url = "https://entrylens.test"
    private val api = "$url/api/v1"
    private val site = Site("Museum", url)
    private val http = FakeHttp()
    private val installer = FakeInstaller()
    private val devEui = "AC1F09FFFE2C9CA4"
    private val uid = byteArrayOf(1, 2, 3)
    private val patch = ByteArray(2000) { (it * 7).toByte() }
    private val unauthorized = HttpResponse(401, ByteArray(0))
    private val loggedIn = FakeStore(site, "session=1")

    /** The app's screen while it is in front; null in the background. */
    private var screen: Job? = null

    private fun TestScope.show(vm: AppViewModel) {
        screen = backgroundScope.launch(Dispatchers.Main) { vm.state.collect {} }
    }

    /** Runs [body] with the app started on [store] and in front; ends the app's work after it. */
    private fun app(store: FakeStore = loggedIn, body: TestScope.(AppViewModel) -> Unit) = runTest {
        Dispatchers.setMain(UnconfinedTestDispatcher(testScheduler))
        val vm = AppViewModel(
            store, File(folder.root, "firmware"), installer, { _, cookie -> http.with(cookie) },
            StandardTestDispatcher(testScheduler),
        )
        try {
            show(vm)
            runCurrent()
            body(vm)
        } finally {
            vm.viewModelScope.cancel()
            screen?.cancel()
            runCurrent()
            Dispatchers.resetMain()
        }
    }

    private fun serve(lastReport: Long? = null, assignedTo: Int? = 1) {
        fun doorway(id: Int, sensor: String?) = """{"id": $id, "inside_room": 1, "outside_room": 2,
            "dev_eui": ${sensor?.let { "\"$it\"" }}, "last_report": ${lastReport.takeIf { id == assignedTo }}}"""
        http.responses["$api/session"] = ok("""{"name": "eva", "role": "admin"}""")
        http.responses["$api/login"] = ok("""{"name": "eva", "role": "admin"}""", cookies = listOf("session=2; Path=/"))
        http.responses["$api/login/code"] = http.responses.getValue("$api/login")
        http.responses["$api/rooms"] = ok("""[{"id": 1, "name": "Hall"}, {"id": 2, "name": "Shop"}]""")
        http.responses["$api/doorways"] = ok(
            "[" + doorway(1, devEui.takeIf { assignedTo == 1 }) + "," +
                doorway(2, if (assignedTo == 2) devEui else "00000000000000AA") + "]",
        )
        val entry = """"file": "%s", "size": ${patch.size}, "sha256": "${sha256(patch)}""""
        http.responses["$url/firmware/index.json"] = ok(
            """{"version": "1.1.0", "full": {${entry.format("full.patch")}},
                "patches": [{"from": "1.0.0", ${entry.format("delta.patch")}}]}""",
        )
        for (f in listOf("full.patch", "delta.patch")) {
            http.responses["$url/firmware/$f"] = HttpResponse(200, patch)
        }
    }

    private fun sensorTag(mailbox: Mailbox? = null) = FakeTag(
        uid,
        tagMemory(
            "LW:D0:0000000000000000:$devEui:FFFF0001:C21EB", tagRecord("Firmware", "1.0.0", 41),
            tagRecord("Bootloader", "1.0.0", 43),
        ),
        mailbox,
    )

    private fun code(site: String = "Museum", server: String = url) =
        """{"entrylens": 1, "server": "$server", "site": "$site", "code": "Jx0vQk4"}"""

    @Test
    fun pairsByTheCodeAndLogsOut() {
        val store = FakeStore()
        serve()
        app(store) { vm ->
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertNull(vm.state.value.site)
            vm.scanned("https://example.org")
            assertEquals("Not an Entrylens code", vm.state.value.loginError!!.english())

            vm.scanned(code())
            vm.confirmServer(true)
            runCurrent()
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertEquals("eva", vm.state.value.user)
            assertEquals(site, store.site)
            assertEquals("session=2", store.cookie)
            assertEquals(setOf("full.patch", "delta.patch"), vm.state.value.downloaded)

            vm.logout()
            runCurrent()
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertEquals(site, vm.state.value.site) // still paired
            assertNull(store.cookie)
            assertTrue("POST $api/logout" in http.requests)
        }
    }

    /** Anyone can make a code with the museum's name: another server is not contacted unasked. */
    @Test
    fun asksBeforeItConnectsToAnotherServer() {
        serve()
        val store = FakeStore(site)
        app(store) { vm ->
            val other = "https://other.test"
            vm.scanned(code(server = other))
            runCurrent()
            assertEquals("other.test", vm.state.value.confirmCode!!.site.address)
            assertEquals(emptyList<String>(), http.requests)

            vm.confirmServer(false)
            runCurrent()
            assertNull(vm.state.value.confirmCode)
            assertEquals(emptyList<String>(), http.requests)
            assertEquals(site, store.site)

            vm.scanned(code(server = other))
            vm.confirmServer(true)
            runCurrent()
            assertEquals(listOf("POST $other/api/v1/login/code"), http.requests)

            // The paired server needs no question
            vm.scanned(code())
            assertNull(vm.state.value.confirmCode)
            runCurrent()
            assertEquals(Screen.MAIN, vm.state.value.screen)
        }
    }

    /** A login to another server between two requests: the second still sends the first's cookie. */
    @Test
    fun aServerNeverGetsTheCookieOfAnother() {
        serve()
        val store = FakeStore(site, "session=1")
        app(store) { vm ->
            http.during = {
                if (it == "GET $api/rooms") store.logIn(Site("Other", "https://other.test"), "session=2")
            }
            http.requests.clear()
            http.cookies.clear()
            vm.onTag(sensorTag())
            runCurrent()
            assertEquals("session=2", store.cookie)
            assertEquals("session=1", http.cookies[http.requests.indexOf("GET $api/doorways")])
        }
    }

    /** The logout is at once, also when the server does not respond, and ends only its own session. */
    @Test
    fun logsOutWithoutWaitingForTheServer() {
        serve()
        app { vm ->
            var during: UiState? = null
            http.during = {
                if (it == "POST $api/logout") {
                    during = vm.state.value
                    vm.login("eva", "secret") // a new session meanwhile
                }
            }
            http.cookies.clear()
            vm.logout()
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertNull(loggedIn.cookie)
            runCurrent()
            assertEquals(Screen.LOGIN, during!!.screen)
            assertEquals("session=1", http.cookies.first())
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertEquals("session=2", loggedIn.cookie)

            http.during = {}
            http.offline = true
            vm.logout()
            runCurrent()
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertNull(vm.state.value.loginError)
        }
    }

    @Test
    fun saysWhyALoginFailed() {
        serve()
        app(FakeStore(site)) { vm ->
            fun attempt(answer: HttpResponse?): String {
                http.offline = answer == null
                if (answer != null) http.responses["$api/login"] = answer
                vm.login("eva", "secret")
                runCurrent()
                assertEquals(Screen.LOGIN, vm.state.value.screen)
                assertFalse(vm.state.value.loginBusy)
                return vm.state.value.loginError!!.english()
            }
            assertEquals("Wrong name or password", attempt(unauthorized))
            assertEquals(
                "Too many attempts: try again in 30 s", attempt(HttpResponse(429, ByteArray(0), retryAfter = "30")),
            )
            assertEquals("Too many attempts: try again later", attempt(HttpResponse(429, ByteArray(0))))
            val viewer = ok("""{"name": "jan", "role": "viewer"}""", cookies = listOf("session=3"))
            assertEquals("Needs an administrator account", attempt(viewer))
            assertEquals("POST $api/logout", http.requests.last())
            assertEquals("No connection to the server at Museum (entrylens.test)", attempt(null))
        }
    }

    @Test
    fun startsWithTheStoredSession() {
        serve()
        app { vm -> assertEquals(Screen.MAIN, vm.state.value.screen) }
        http.offline = true
        app { vm ->
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertTrue(vm.state.value.offline)
            assertEquals("1.1.0", vm.state.value.index!!.version) // downloaded before
        }
        http.offline = false
        http.responses["$api/session"] = HttpResponse(502, ByteArray(0))
        app { vm ->
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertFalse(vm.state.value.offline)
            assertEquals("HTTP 502", vm.state.value.serverError!!.english())
        }
        http.responses["$api/session"] = unauthorized
        app { vm ->
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertNull(loggedIn.cookie)
        }
    }

    @Test
    fun aTapShowsTheSensorAndKeepsItFresh() {
        serve()
        app { vm ->
            vm.onTag(sensorTag())
            assertTrue(vm.state.value.reading)
            runCurrent()
            val s = vm.state.value
            assertEquals(devEui, s.tag!!.sensor!!.devEui)
            assertEquals(1L, s.doorway!!.id)
            assertNull(s.doorway!!.lastReport)
            assertEquals("1.0.0", s.transfer!!.base)

            serve(lastReport = 1000)
            advanceTimeBy(11_000)
            assertEquals(1000L, vm.state.value.doorway!!.lastReport)

            http.offline = true
            advanceTimeBy(10_000)
            assertTrue(vm.state.value.offline)
            assertEquals(1L, vm.state.value.doorway!!.id)
            http.offline = false

            // Another tap, which the phone leaves too soon
            vm.onTag(sensorTag().apply { gone = true })
            runCurrent()
            assertNull(vm.state.value.tag)
            assertEquals("Hold the phone still and tap again", vm.state.value.readError!!.english())
            val requests = http.requests.size
            advanceTimeBy(60_000)
            assertEquals(requests, http.requests.size) // nothing is refreshed without a sensor
        }
    }

    @Test
    fun asksTheServerForNothingInTheBackground() {
        serve()
        app { vm ->
            vm.onTag(sensorTag())
            runCurrent()
            screen!!.cancel()
            val requests = http.requests.size
            advanceTimeBy(600_000)
            assertEquals(requests, http.requests.size)

            serve(lastReport = 1000)
            show(vm)
            runCurrent()
            assertEquals(1000L, vm.state.value.doorway!!.lastReport) // at once when back in front
        }
    }

    @Test
    fun aSessionThatEndsAsksForTheLogin() {
        serve()
        app { vm ->
            vm.onTag(sensorTag())
            runCurrent()
            http.responses["$api/rooms"] = unauthorized
            advanceTimeBy(11_000)
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertEquals("The session has ended: log in again", vm.state.value.loginError!!.english())
            assertNull(loggedIn.cookie)
            val requests = http.requests.size
            advanceTimeBy(60_000)
            assertEquals(requests, http.requests.size)
        }
    }

    /** A refusal that comes after another tap is not about what the app shows now. */
    @Test
    fun aLateRefusalIsDropped() {
        serve()
        app { vm ->
            val rooms = http.responses.getValue("$api/rooms")
            var requests = 0
            http.during = {
                if (it == "GET $api/rooms") {
                    http.responses["$api/rooms"] = if (++requests == 1) unauthorized else rooms
                    if (requests == 1) vm.onTag(sensorTag())
                }
            }
            vm.onTag(sensorTag())
            runCurrent()
            assertEquals(2, requests)
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertFalse("POST $api/logout" in http.requests) // which would end the session
            assertEquals(1L, vm.state.value.doorway!!.id)
        }
    }

    @Test
    fun assignsTheSensorAfterAskingToReplaceAnother() {
        serve()
        app { vm ->
            vm.onTag(sensorTag())
            runCurrent()
            val target = vm.state.value.doorways!!.single { it.id == 2L }
            vm.choose(target)
            assertEquals(target, vm.state.value.confirmReplace)
            vm.confirmReplace(false)
            assertFalse(http.requests.any { it.startsWith("PUT") })

            vm.choose(target)
            vm.confirmReplace(true)
            assertTrue(vm.state.value.assigning)
            for (id in 1..2) http.responses["$api/doorways/$id"] = ok("""{"id": $id, "inside_room": 1}""")
            http.during = { if (it.startsWith("PUT $api/doorways/2")) serve(assignedTo = 2) }
            runCurrent()
            assertEquals(
                listOf("PUT $api/doorways/1", "PUT $api/doorways/2"), http.requests.filter { it.startsWith("PUT") },
            )
            assertFalse(vm.state.value.assigning)
            assertEquals(2L, vm.state.value.doorway!!.id)
        }
    }

    /** The user logs out while an assignment is under way: how it ends concerns no one any more. */
    @Test
    fun anAssignmentThatFailsAfterTheLogoutIsDropped() {
        serve()
        for (answer in listOf(unauthorized, HttpResponse(500, ByteArray(0)))) {
            app(FakeStore(site, "session=1")) { vm ->
                vm.onTag(sensorTag())
                runCurrent()
                http.responses["$api/doorways/1"] = answer
                http.during = { if (it.startsWith("PUT")) vm.logout() }
                http.requests.clear()
                vm.choose(null)
                runCurrent()
                assertEquals(listOf("PUT $api/doorways/1", "POST $api/logout"), http.requests)
                assertEquals(Screen.LOGIN, vm.state.value.screen)
                assertNull(vm.state.value.loginError)
                assertNull(vm.state.value.serverError)
            }
        }
    }

    @Test
    fun updatesTheFirmware() {
        serve()
        val sensor = FakeSensor()
        app { vm ->
            vm.onTag(sensorTag(sensor))
            runCurrent()
            vm.startUpload()
            assertEquals(Screen.UPLOAD, vm.state.value.screen)
            runCurrent()
            assertArrayEquals(patch, sensor.received)
            val s = vm.state.value
            assertEquals(Screen.MAIN, s.screen)
            assertTrue(s.updated)
            assertFalse(s.resultWarning)
            assertEquals("Updated to 1.1.0. Tap the sensor again when its LED is steady green.", s.result!!.english())

            // The sensor stays shown, and fresh; the next tap clears the result
            serve(lastReport = 1000)
            advanceTimeBy(11_000)
            assertEquals(1000L, vm.state.value.doorway!!.lastReport)
            vm.onTag(sensorTag())
            assertNull(vm.state.value.result)
        }
    }

    @Test
    fun aFailedUpdateStaysExplainedWhenTheTagIsReportedAgain() {
        serve()
        app { vm ->
            vm.onTag(sensorTag(FakeSensor(result = 2)))
            runCurrent()
            vm.startUpload()
            runCurrent()
            vm.onTag(sensorTag())
            runCurrent()
            assertTrue(vm.state.value.resultWarning)
            assertEquals(
                "The sensor refused the update: wrong hash or signature", vm.state.value.result!!.english(),
            )
        }
    }

    @Test
    fun aCancelledUpdateGoesBackToTheSensor() {
        serve()
        app { vm ->
            vm.onTag(sensorTag()) // no mailbox: the phone has left
            runCurrent()
            vm.startUpload()
            runCurrent()
            assertEquals(Screen.UPLOAD, vm.state.value.screen)
            vm.cancelUpload()
            assertEquals(Screen.MAIN, vm.state.value.screen)
            assertEquals("The update was cancelled", vm.state.value.result!!.english())
            assertFalse(vm.state.value.resultWarning)
        }
    }

    /** The refresh of the main screen finds the session ended after the upload has started. */
    @Test
    fun aRefusalFromBeforeTheUploadDoesNotDisturbIt() {
        serve()
        val sensor = FakeSensor()
        app { vm ->
            vm.onTag(sensorTag(sensor))
            runCurrent()
            http.responses["$api/rooms"] = unauthorized
            val states = mutableListOf<UiState>()
            http.during = {
                if (it == "GET $api/rooms") {
                    states += vm.state.value
                    if (states.size == 1) vm.startUpload()
                }
            }
            advanceTimeBy(11_000)
            assertArrayEquals(patch, sensor.received)
            // The refresh after the upload then finds the same
            assertEquals(2, states.size)
            assertEquals(Screen.MAIN, states[1].screen)
            assertTrue(states[1].updated)
            assertEquals(Screen.LOGIN, vm.state.value.screen)
        }
    }

    /** An assignment under way when the upload starts finds the session ended. */
    @Test
    fun aSessionThatEndsStopsTheUpload() {
        serve()
        val sensor = FakeSensor()
        app { vm ->
            vm.onTag(sensorTag(sensor))
            runCurrent()
            http.responses["$api/doorways/1"] = unauthorized
            http.during = { if (it.startsWith("PUT")) vm.startUpload() }
            vm.choose(null)
            runCurrent()
            assertEquals(Screen.LOGIN, vm.state.value.screen)
            assertNull(vm.state.value.upload)
            vm.onTag(sensorTag(sensor))
            advanceTimeBy(60_000)
            assertEquals(0, sensor.starts)
            assertEquals(Screen.LOGIN, vm.state.value.screen)
        }
    }

    @Test
    fun updatesItself() {
        serve()
        val apk = byteArrayOf(5, 6, 7)
        http.responses["$url/app/index.json"] =
            ok("""{"version": "99.0.0", "file": "entrylens-99.0.0.apk", "sha256": "${sha256(apk)}"}""")
        http.responses["$url/app/entrylens-99.0.0.apk"] = HttpResponse(200, apk)
        app { vm ->
            assertEquals("99.0.0", vm.state.value.appUpdate!!.release.version)
            installer.allowed = false
            vm.updateApp()
            runCurrent()
            assertTrue(installer.settingOpened)
            assertNull(installer.installed)
            assertEquals(
                "Allow Entrylens to install apps, then update again", vm.state.value.appUpdate!!.error!!.english(),
            )

            installer.allowed = true
            vm.updateApp()
            runCurrent()
            assertArrayEquals(apk, installer.installed)

            http.responses["$url/app/entrylens-99.0.0.apk"] = HttpResponse(200, byteArrayOf(0))
            vm.updateApp()
            runCurrent()
            assertEquals(
                "The download failed: entrylens-99.0.0.apk is damaged", vm.state.value.appUpdate!!.error!!.english(),
            )
        }
    }
}
