// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import io.github.gotthardp.entrylens.english
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class LoginCodeTest {
    private fun code(
        format: String = "1", site: String = "Naše místo",
        server: String = "https://entrylens.example.org",
    ) = """{"entrylens":$format,"site":"$site","server":"$server","code":"Jx0vQk4"}"""

    private fun error(text: String, allowHttp: Boolean = false): String? = try {
        LoginCode.parse(text, allowHttp)
        null
    } catch (e: BadCode) {
        e.text.english()
    }

    @Test
    fun parsesTheCode() {
        val c = LoginCode.parse(code(), allowHttp = false)
        assertEquals(Site("Naše místo", "https://entrylens.example.org"), c.site)
        assertEquals("Jx0vQk4", c.code)
        assertEquals("Naše místo (entrylens.example.org)", c.site.label)
        assertFalse("the code is not logged", c.toString().contains("Jx0vQk4"))
        // The name is only displayed: the pairing works without it
        assertEquals("entrylens.example.org", LoginCode.parse(code(site = " "), false).site.label)
    }

    @Test
    fun refusesOtherCodes() {
        for (text in listOf(
            "", "https://example.org", "{}", "12", """{"entrylens":1}""", code(format = "\"1\""),
            code(server = "entrylens.example.org"), code(server = "ftp://example.org"),
            code(server = "https://example.org/path"), code(server = "https://user@example.org"),
            code(server = "https://entryIens.example.org"), // a capital I for the l
        )) assertEquals(text, "Not an Entrylens code", error(text))
        assertEquals("Update the app to use this code", error(code(format = "2")))
    }

    @Test
    fun plainHttpOnlyWhenAllowed() {
        val text = code(server = "http://192.0.2.10:8080")
        assertEquals("The server's address is not secure (HTTPS)", error(text))
        assertEquals(null, error(text, allowHttp = true))
    }
}
