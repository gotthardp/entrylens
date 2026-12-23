// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import io.github.gotthardp.entrylens.english
import java.io.IOException
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ServerTest {
    private val http = FakeHttp()
    private val server = Server("http://s", http)

    private val doorwaysJson = """[
        {"id": 1, "inside_room": 10, "outside_room": 11, "dev_eui": "AC1F09FFFE2C9CA4",
         "last_report": 1766000000, "fault": 0, "has_passages": true, "no_passage": false,
         "no_report": false, "low_voltage": false},
        {"id": 2, "inside_room": 10, "outside_room": null, "dev_eui": null, "last_report": null,
         "fault": 0, "has_passages": false, "no_passage": true, "no_report": true,
         "low_voltage": false, "note": "north door"}]"""

    @Test
    fun loginKeepsTheCookie() {
        http.responses["http://s/api/v1/login"] = ok(
            """{"name": "anna", "role": "admin", "version": "1.0"}""",
            cookies = listOf("entrylens=abc123; Path=/; HttpOnly; SameSite=Strict"),
        )
        val (session, cookie) = server.login("anna", "secret password")
        assertTrue(session.admin)
        assertEquals("entrylens=abc123", cookie)
        assertEquals("secret password", JSONObject(http.bodies.single()).getString("password"))
    }

    @Test
    fun loginErrors() {
        http.responses["http://s/api/v1/login"] = HttpResponse(401, """{"error": "x"}""".toByteArray())
        try {
            server.login("a", "b"); throw AssertionError()
        } catch (e: ServerError) {
            assertEquals("Wrong name or password", e.text.english())
        }
        http.responses["http://s/api/v1/login"] = HttpResponse(429, ByteArray(0), retryAfter = "30")
        try {
            server.login("a", "b"); throw AssertionError()
        } catch (e: Throttled) {
            assertEquals(30, e.retryAfter)
        }
        http.responses["http://s/api/v1/session"] = HttpResponse(401, ByteArray(0))
        try {
            server.session(); throw AssertionError()
        } catch (e: Unauthorized) {
        }
    }

    @Test
    fun answersThatAreNotTheServers() { // e.g. a network's own login page: no crash
        for (path in listOf("session", "rooms", "doorways")) http.responses["http://s/api/v1/$path"] = ok("<html>")
        for (request in listOf(server::session, server::rooms, server::doorways)) try {
            request(); throw AssertionError()
        } catch (e: IOException) {
            assertEquals("not an Entrylens server", e.message)
        }
    }

    @Test
    fun loginWithACode() {
        val url = "http://s/api/v1/login/code"
        http.responses[url] = ok(
            """{"name": "anna", "role": "admin", "version": "1.0"}""",
            cookies = listOf("entrylens=abc123; Path=/; HttpOnly; SameSite=Strict"),
        )
        val (session, cookie) = server.loginWithCode("Jx0vQk4")
        assertEquals("anna", session.name)
        assertEquals("entrylens=abc123", cookie)
        assertEquals("Jx0vQk4", JSONObject(http.bodies.single()).getString("code"))
        http.responses[url] = HttpResponse(401, """{"error": "x"}""".toByteArray())
        try {
            server.loginWithCode("Jx0vQk4"); throw AssertionError()
        } catch (e: ServerError) {
            assertEquals("This code was already used or has expired. Scan the new one.", e.text.english())
        }
        // Another web server at the address
        http.responses[url] = ok("<html>")
        try {
            server.loginWithCode("Jx0vQk4"); throw AssertionError()
        } catch (e: IOException) {
        }
    }

    @Test
    fun doorwaysAndLabels() {
        http.responses["http://s/api/v1/doorways"] = ok(doorwaysJson)
        val (a, b) = server.doorways()
        assertEquals(Doorway(1, 10, 11, "AC1F09FFFE2C9CA4", 1766000000, null), a)
        assertNull(b.outsideRoom)
        val rooms = mapOf(10L to "Hall", 11L to "Shop")
        assertEquals("Shop → Hall", doorwayLabel(a, rooms))
        assertEquals("→ Hall (north door)", doorwayLabel(b, rooms))
        assertEquals("→ Hall", doorwayRooms(b, rooms))
    }

    @Test
    fun setDevEuiKeepsTheRoomsAndNote() {
        http.responses["http://s/api/v1/doorways"] = ok(doorwaysJson)
        val b = server.doorways()[1]
        http.responses["http://s/api/v1/doorways/2"] = ok(JSONObject(
            """{"id": 2, "inside_room": 10, "outside_room": null, "dev_eui": "0011223344556677",
                "last_report": null, "note": "north door"}""").toString())
        assertEquals("0011223344556677", server.setDevEui(b, "0011223344556677").devEui)
        val body = JSONObject(http.bodies.last()!!)
        assertEquals(10, body.getLong("inside_room"))
        assertTrue(body.isNull("outside_room"))
        assertEquals("north door", body.getString("note"))
        assertEquals("PUT http://s/api/v1/doorways/2", http.requests.last())
    }

    @Test
    fun serverErrorsCarryTheirMessage() {
        http.responses["http://s/api/v1/rooms"] =
            HttpResponse(403, """{"error": "a request from another site"}""".toByteArray())
        try {
            server.rooms(); throw AssertionError()
        } catch (e: ServerError) {
            assertEquals("a request from another site", e.text.english())
        }
    }
}
