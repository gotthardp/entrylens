// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.uiText
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * The app's HTTP and API client against a real development server, with the development users
 * (server `dev-users.sql`) and an empty database:
 *
 *     ENTRYLENS_TEST_SERVER=http://127.0.0.1:18080 ./gradlew testDebugUnitTest
 *
 * Skipped without ENTRYLENS_TEST_SERVER. It creates rooms and doorways.
 */
class ServerIntegrationTest {
    private val base: String? = System.getenv("ENTRYLENS_TEST_SERVER")?.trimEnd('/')

    @Test
    fun loginAssignAndLogout() {
        assumeTrue(base != null)
        var cookie: String? = null
        val http = UrlHttp(base!!) { cookie }
        val server = Server(base, http)

        try {
            server.session()
            throw AssertionError("a session without login")
        } catch (e: Unauthorized) {
        }
        val (session, c) = server.login("admin", "admin")
        assertTrue(session.admin)
        cookie = c
        assertEquals("admin", server.session().name)

        // Rooms and a doorway, as the web interface creates them
        fun post(path: String, body: JSONObject): JSONObject {
            val r = http.send("POST", "$base/api/v1/$path", body.toString())
            assertEquals(String(r.body), 201, r.code)
            return JSONObject(String(r.body))
        }
        val hall = post("rooms", JSONObject().put("name", "Hall ${System.nanoTime()}")).getLong("id")
        val shop = post("rooms", JSONObject().put("name", "Shop ${System.nanoTime()}")).getLong("id")
        val id = post("doorways", JSONObject().put("inside_room", hall).put("outside_room", shop))
            .getLong("id")

        val rooms = server.rooms().associate { it.id to it.name }
        val doorway = server.doorways().single { it.id == id }
        assertTrue(doorwayLabel(doorway, rooms).matches(Regex("Shop \\d+ → Hall \\d+")))

        val eui = "%016X".format(System.nanoTime())
        val assigned = server.setDevEui(doorway, eui)
        assertEquals(eui, assigned.devEui)
        assertEquals(shop, assigned.outsideRoom)
        assertNull(assigned.lastReport)
        assertNull(server.setDevEui(assigned, null).devEui)

        // The server refuses a request whose Origin is not its own
        val other = UrlHttp("http://elsewhere.example") { cookie }
        val refused = other.send("PUT", "$base/api/v1/doorways/$id",
            JSONObject().put("inside_room", hall).toString())
        assertEquals(403, refused.code)

        // The web page's one-time code starts another session, once
        val made = http.send("POST", "$base/api/v1/app-code", null)
        assertEquals(201, made.code)
        val code = JSONObject(String(made.body)).getString("code")
        val phone = Server(base, UrlHttp(base))
        val (byCode, phoneCookie) = phone.loginWithCode(code)
        assertEquals("admin", byCode.name)
        assertEquals("admin", Server(base, UrlHttp(base) { phoneCookie }).session().name)
        try {
            phone.loginWithCode(code)
            throw AssertionError("a code used twice")
        } catch (e: ServerError) {
            assertEquals(uiText(R.string.login_code_used), e.text)
        }

        server.logout()
        try {
            server.session()
            throw AssertionError("a session after logout")
        } catch (e: Unauthorized) {
        }
    }
}
