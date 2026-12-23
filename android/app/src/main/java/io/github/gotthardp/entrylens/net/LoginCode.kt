// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.uiText
import org.json.JSONException
import org.json.JSONObject

/** The server that the app is paired with. */
data class Site(
    /** The site's name from the server's settings; may be empty. */
    val name: String,
    /** The server's address without a path: "https://entrylens.example.org". */
    val url: String,
) {
    /** The address as the user knows it: "entrylens.example.org", "192.0.2.10:8080". */
    val address: String get() = url.substringAfter("://")

    /** The server in messages: "Site name (entrylens.example.org)". */
    val label: String get() = if (name.isEmpty()) address else "$name ($address)"
}

/** The scanned code cannot be used: [text] says why, for the user. */
class BadCode(val text: UiText) : Exception()

/** The QR code of the web interface's "Android app" page (android DESIGN.md Section 3.1.1). */
data class LoginCode(val site: Site, val code: String) {
    // Without the code, which is as good as a password
    override fun toString() = "LoginCode($site)"

    companion object {
        private const val FORMAT = 1
        private const val NAME_MAX = 100

        /**
         * Scheme, host (or an IPv6 address) and port, without a user name or a path. In lower
         * case, as browsers give it: the user checks the address, and a capital I looks like an l.
         */
        private val ORIGIN = Regex("(https?)://([a-z0-9.-]+|\\[[0-9a-f:.]+])(:[0-9]{1,5})?")

        /** Parses a scanned text; throws [BadCode]. Plain HTTP only when [allowHttp]. */
        fun parse(text: String, allowHttp: Boolean): LoginCode {
            val o = try {
                JSONObject(text)
            } catch (e: JSONException) {
                throw BadCode(NOT_OURS)
            }
            val format = o.opt("entrylens") as? Int ?: throw BadCode(NOT_OURS)
            if (format > FORMAT) throw BadCode(uiText(R.string.code_needs_newer_app))
            val server = o.opt("server") as? String ?: throw BadCode(NOT_OURS)
            val code = o.opt("code") as? String ?: throw BadCode(NOT_OURS)
            val match = ORIGIN.matchEntire(server) ?: throw BadCode(NOT_OURS)
            if (match.groupValues[1] != "https" && !allowHttp) {
                throw BadCode(uiText(R.string.code_not_secure))
            }
            val name = (o.opt("site") as? String).orEmpty().trim().take(NAME_MAX)
            return LoginCode(Site(name, server), code)
        }

        private val NOT_OURS = uiText(R.string.code_not_ours)
    }
}
