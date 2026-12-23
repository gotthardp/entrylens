// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.net.Http
import java.io.IOException
import org.json.JSONException
import org.json.JSONObject

/** The app's release index (android DESIGN.md Section 2). */
data class AppRelease(val version: String, val file: String, val sha256: String) {

    /** Whether this is a later version than [installed]; false if either is not like "1.10.0". */
    fun isNewerThan(installed: String): Boolean {
        val (a, b) = listOf(version, installed).map { v -> v.split('.').map { it.toIntOrNull() ?: return false } }
        for (i in 0 until maxOf(a.size, b.size)) {
            val difference = a.getOrElse(i) { 0 } - b.getOrElse(i) { 0 }
            if (difference != 0) return difference > 0
        }
        return false
    }

    /** The APK; throws like [Http.download]. */
    fun download(http: Http, baseUrl: String, onPercent: (Int) -> Unit = {}): ByteArray =
        http.download("$baseUrl/app/$file", file, sha256, onPercent)

    companion object {
        /**
         * The server's current release, null if it has none. IOException when the server cannot be
         * reached or its index is damaged.
         */
        fun fetch(http: Http, baseUrl: String): AppRelease? {
            val r = http.get("$baseUrl/app/index.json")
            if (r.code != 200) return null
            return try {
                parse(String(r.body, Charsets.UTF_8))
            } catch (e: JSONException) {
                throw IOException("damaged app index", e)
            } catch (e: IllegalArgumentException) {
                throw IOException("damaged app index", e)
            }
        }

        fun parse(json: String): AppRelease {
            val o = JSONObject(json)
            return AppRelease(
                o.getString("version"), plainFileName(o.getString("file")), o.getString("sha256").lowercase(),
            )
        }
    }
}
