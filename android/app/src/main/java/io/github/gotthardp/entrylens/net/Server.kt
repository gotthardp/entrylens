// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.uiText
import java.io.IOException
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject

data class Session(val name: String, val role: String) {
    val admin: Boolean get() = role == "admin"
}

data class Room(val id: Long, val name: String)

data class Doorway(
    val id: Long,
    val insideRoom: Long,
    /** null for a doorway to the outside corridor. */
    val outsideRoom: Long?,
    val devEui: String?,
    /** When its sensor last reported (Unix time); null before the first report. */
    val lastReport: Long?,
    /** "north door", to tell doorways between the same rooms apart; null if the server has none. */
    val note: String?,
)

/** The session ended or never existed: log in again. */
class Unauthorized : IOException("not logged in")

/** Too many failed logins: try again after [retryAfter] seconds. */
class Throttled(val retryAfter: Int?) : IOException("too many attempts")

/** The server refused a request: [text] says why, for the user. */
class ServerError(val text: UiText) : IOException()

/** The server's API (server DESIGN.md "API"), as an administrator. */
class Server(private val baseUrl: String, private val http: Http) {

    /** Logs in; returns the session and its cookie (`name=value`). */
    fun login(name: String, password: String): Pair<Session, String> {
        val r = http.send(
            "POST", "$baseUrl/api/v1/login",
            JSONObject().put("name", name).put("password", password).toString(),
        )
        if (r.code == 401) throw ServerError(uiText(R.string.login_wrong))
        if (r.code == 429) throw Throttled(r.retryAfter?.toIntOrNull())
        return started(r)
    }

    /** Logs in with the one-time code of the "Android app" page, as [login]. */
    fun loginWithCode(code: String): Pair<Session, String> {
        val r = http.send("POST", "$baseUrl/api/v1/login/code", JSONObject().put("code", code).toString())
        if (r.code == 401) throw ServerError(uiText(R.string.login_code_used))
        return started(r)
    }

    private fun started(r: HttpResponse): Pair<Session, String> {
        val session = session(checked(r))
        val cookie = r.cookies.firstOrNull()?.substringBefore(';')?.trim()
            ?: throw IOException("the server set no session cookie")
        return session to cookie
    }

    fun session(): Session = session(checked(http.get("$baseUrl/api/v1/session")))

    /** Ends the session, if the server can be reached: the app forgets it in any case. */
    fun logout() {
        try {
            http.send("POST", "$baseUrl/api/v1/logout", null)
        } catch (e: IOException) {
        }
    }

    fun rooms(): List<Room> = list("rooms") { Room(it.getLong("id"), it.getString("name")) }

    fun doorways(): List<Doorway> = list("doorways", ::doorway)

    private fun <T> list(name: String, item: (JSONObject) -> T): List<T> =
        parsed(checked(http.get("$baseUrl/api/v1/$name"))) { text ->
            val a = JSONArray(text)
            (0 until a.length()).map { item(a.getJSONObject(it)) }
        }

    /** Sets the doorway's DevEUI (null: none), keeping its rooms and note. */
    fun setDevEui(d: Doorway, devEui: String?): Doorway {
        val body = JSONObject()
            .put("inside_room", d.insideRoom)
            .put("outside_room", d.outsideRoom ?: JSONObject.NULL)
            .put("dev_eui", devEui ?: JSONObject.NULL)
        if (d.note != null) body.put("note", d.note)
        val r = checked(http.send("PUT", "$baseUrl/api/v1/doorways/${d.id}", body.toString()))
        return parsed(r) { doorway(JSONObject(it)) }
    }

    private fun checked(r: HttpResponse): HttpResponse {
        if (r.code == 401) throw Unauthorized()
        if (r.code !in 200..299) {
            val message = try {
                JSONObject(String(r.body, Charsets.UTF_8)).getString("error")
            } catch (e: Exception) {
                "HTTP ${r.code}"
            }
            throw ServerError(UiText.Plain(message))
        }
        return r
    }

    private fun session(r: HttpResponse): Session = parsed(r) {
        val o = JSONObject(it)
        Session(o.getString("name"), o.getString("role"))
    }

    private fun <T> parsed(r: HttpResponse, parse: (String) -> T): T = try {
        parse(String(r.body, Charsets.UTF_8))
    } catch (e: JSONException) {
        throw IOException("not an Entrylens server") // e.g. a network's own login page
    }

    private fun doorway(o: JSONObject) = Doorway(
        o.getLong("id"),
        o.getLong("inside_room"),
        o.optLongOrNull("outside_room"),
        o.optStringOrNull("dev_eui"),
        o.optLongOrNull("last_report"),
        o.optStringOrNull("note")?.ifBlank { null },
    )
}

private fun JSONObject.optLongOrNull(key: String): Long? = if (isNull(key)) null else getLong(key)

private fun JSONObject.optStringOrNull(key: String): String? = if (isNull(key)) null else getString(key)

/**
 * A doorway's label in the app (android DESIGN.md Section 3.2.1): its rooms in the direction in,
 * outside room to inside room, "B → A" or "→ A" from the outside corridor, then its note.
 */
fun doorwayLabel(d: Doorway, rooms: Map<Long, String>): String {
    val base = doorwayRooms(d, rooms)
    return if (d.note != null) "$base (${d.note})" else base
}

/** The doorway's rooms only: "B → A", or "→ A" from the outside corridor. */
fun doorwayRooms(d: Doorway, rooms: Map<Long, String>): String {
    val inside = rooms[d.insideRoom] ?: "?"
    val outside = d.outsideRoom?.let { rooms[it] ?: "?" }
    return if (outside != null) "$outside → $inside" else "→ $inside"
}
