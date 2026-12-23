// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import android.content.Context
import io.github.gotthardp.entrylens.net.Site

/** The paired server and the login, kept over the app's restarts; a fake in tests. */
interface SessionStore {
    /** null before the first pairing. */
    val site: Site?

    /** The session's cookie, `name=value`; null when logged out. */
    val cookie: String?

    fun logIn(site: Site, cookie: String)

    /** Forgets the cookie; the app stays paired. */
    fun logOut()
}

class PreferencesSessionStore(context: Context) : SessionStore {
    private val prefs = context.getSharedPreferences("session", Context.MODE_PRIVATE)

    override val site: Site?
        get() = prefs.getString(SERVER, null)?.let { Site(prefs.getString(NAME, null).orEmpty(), it) }

    override val cookie: String? get() = prefs.getString(COOKIE, null)

    override fun logIn(site: Site, cookie: String) =
        prefs.edit().putString(SERVER, site.url).putString(NAME, site.name).putString(COOKIE, cookie).apply()

    override fun logOut() = prefs.edit().remove(COOKIE).apply()

    private companion object {
        const val SERVER = "server"
        const val NAME = "name"
        const val COOKIE = "cookie"
    }
}
