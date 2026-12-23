// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.net.FakeHttp
import io.github.gotthardp.entrylens.net.ok
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

class AppReleaseTest {
    private fun index(file: String = "entrylens-1.1.0.apk") =
        AppRelease.parse("""{"version": "1.1.0", "file": "$file", "sha256": "${sha256("apk".toByteArray())}"}""")

    @Test
    fun onlyLaterVersionsAreNewer() {
        fun newer(version: String, installed: String) = AppRelease(version, "", "").isNewerThan(installed)
        val expected = mapOf(
            ("1.1.0" to "1.0.9") to true, ("1.10.0" to "1.9.0") to true, ("2.0" to "1.9.9") to true,
            ("1.1.0" to "1.1.0") to false, ("1.0.9" to "1.1.0") to false, ("1.1" to "1.1.0") to false,
            ("latest" to "1.1.0") to false,
        )
        assertEquals(expected, expected.mapValues { (v, _) -> newer(v.first, v.second) })
    }

    @Test
    fun downloadsAndChecksTheApk() {
        val http = FakeHttp()
        val url = "http://s/app/entrylens-1.1.0.apk"
        http.responses[url] = ok("apk")
        assertArrayEquals("apk".toByteArray(), index().download(http, "http://s"))
        http.responses[url] = ok("other")
        assertThrows(DownloadFailed::class.java) { index().download(http, "http://s") }
        http.responses.remove(url)
        assertThrows(DownloadFailed::class.java) { index().download(http, "http://s") }
    }

    @Test
    fun refusesAPathAsTheFile() {
        assertThrows(IllegalArgumentException::class.java) { index("../firmware/x.apk") }
    }
}
