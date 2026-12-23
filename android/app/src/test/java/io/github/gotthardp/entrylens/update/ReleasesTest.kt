// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.english
import io.github.gotthardp.entrylens.net.FakeHttp
import io.github.gotthardp.entrylens.net.HttpResponse
import io.github.gotthardp.entrylens.net.ok
import io.github.gotthardp.entrylens.nfc.FirmwareState
import java.io.File
import java.io.IOException
import java.nio.file.Files
import kotlin.concurrent.thread
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ReleasesTest {
    private val full = "full image".toByteArray()
    private val patch = "patch".toByteArray()

    private fun entry(name: String, data: ByteArray) =
        """{"file": "$name", "size": ${data.size}, "sha256": "${sha256(data)}"}"""

    private val indexJson = """{"version": "1.3.0", "full": ${entry("entrylens-1.3.0.patch", full)},
        "patches": [${entry("entrylens-1.2.0-1.3.0.patch", patch).dropLast(1)}, "from": "1.2.0"}]}"""

    @Test
    fun choosesThePatchOrTheFullImage() {
        val index = FirmwareIndex.parse(indexJson)
        val again = index.transferFor(FirmwareState.Version("1.3.0"))!!
        assertTrue(again.full && again.reinstall)
        assertEquals("entrylens-1.3.0.patch", again.file.file)
        assertNull(index.transferFor(FirmwareState.Installing))
        val p = index.transferFor(FirmwareState.Version("1.2.0"))!!
        assertEquals(Pair("entrylens-1.2.0-1.3.0.patch", "1.2.0"), Pair(p.file.file, p.base))
        for (s in listOf(FirmwareState.Version("1.3.0-1-gabcdef0-dirty"), FirmwareState.NotRunning,
            FirmwareState.Unknown)) {
            val t = index.transferFor(s)!!
            assertTrue(t.full)
            assertEquals("entrylens-1.3.0.patch", t.file.file)
        }
    }

    @Test(expected = IllegalArgumentException::class)
    fun refusesAPathAsFileName() {
        FirmwareIndex.parse(indexJson.replace("entrylens-1.3.0.patch", "../x"))
    }

    @Test
    fun downloadsChecksAndCleansUp() {
        val dir = Files.createTempDirectory("fw").toFile()
        val http = FakeHttp()
        val base = "https://entrylens.example.org"
        http.responses["$base/firmware/index.json"] = ok(indexJson, etag = "\"e1\"")
        http.responses["$base/firmware/entrylens-1.3.0.patch"] = ok(String(full))
        http.responses["$base/firmware/entrylens-1.2.0-1.3.0.patch"] = ok(String(patch))
        File(dir, "entrylens-1.2.0.patch").writeText("old release")
        val downloads = FirmwareDownloads(dir, http, base)

        val index = downloads.refresh()
        assertArrayEquals(full, downloads.read(index.full))
        assertArrayEquals(patch, downloads.read(index.patches.getValue("1.2.0")))
        assertFalse(File(dir, "entrylens-1.2.0.patch").exists())

        // Unchanged: a 304 with the ETag, and no file downloaded again
        http.requests.clear()
        http.responses["$base/firmware/index.json"] = HttpResponse(304, ByteArray(0))
        assertEquals(index, downloads.refresh())
        assertEquals(listOf("GET $base/firmware/index.json \"e1\""), http.requests)

        // Offline: not a DownloadFailed, and the cached index and files stay
        http.offline = true
        try {
            downloads.refresh()
            throw AssertionError("not offline")
        } catch (e: IOException) {
            assertFalse(e is DownloadFailed)
        }
        assertEquals(index, downloads.cached())
        assertArrayEquals(full, downloads.read(index.full))
    }

    /** Else the server would keep answering that the index is unchanged. */
    @Test
    fun aDamagedStoredIndexIsFetchedAgain() {
        val dir = Files.createTempDirectory("fw").toFile()
        val http = FakeHttp()
        http.responses["b/firmware/index.json"] = ok(indexJson, etag = "\"e1\"")
        http.responses["b/firmware/entrylens-1.3.0.patch"] = ok(String(full))
        http.responses["b/firmware/entrylens-1.2.0-1.3.0.patch"] = ok(String(patch))
        val downloads = FirmwareDownloads(dir, http, "b")
        val index = downloads.refresh()

        File(dir, "index.json").writeText("")
        assertNull(downloads.cached())
        http.requests.clear()
        assertEquals(index, downloads.refresh())
        assertEquals(listOf("GET b/firmware/index.json"), http.requests) // without the ETag
        assertEquals(index, downloads.cached())
    }

    /** A second refresh, also after a new login, waits for the first one and uses its files. */
    @Test
    fun oneRefreshAtATime() {
        val dir = Files.createTempDirectory("fw").toFile()
        val http = FakeHttp()
        http.responses["b/firmware/index.json"] = ok(indexJson)
        http.responses["b/firmware/entrylens-1.3.0.patch"] = ok(String(full))
        http.responses["b/firmware/entrylens-1.2.0-1.3.0.patch"] = ok(String(patch))
        var second: Thread? = null
        var started = 0
        http.during = {
            if (it == "GET b/firmware/entrylens-1.3.0.patch" && second == null) {
                second = thread { FirmwareDownloads(dir, http, "b").refresh() }
                Thread.sleep(300) // time for the second to start
                started = http.requests.size
            }
        }
        val index = FirmwareDownloads(dir, http, "b").refresh()
        second!!.join()
        assertEquals(2, started) // the first one's
        assertEquals(1, http.requests.count { it.endsWith("/entrylens-1.3.0.patch") })
        assertArrayEquals(full, FirmwareDownloads(dir, http, "b").read(index.full))
    }

    @Test
    fun aWrongDownloadIsNotKept() {
        val dir = Files.createTempDirectory("fw").toFile()
        val http = FakeHttp()
        http.responses["b/firmware/index.json"] = ok(indexJson)
        http.responses["b/firmware/entrylens-1.3.0.patch"] = ok("full imagE")
        try {
            FirmwareDownloads(dir, http, "b").refresh()
            throw AssertionError("not refused")
        } catch (e: DownloadFailed) {
            assertEquals("entrylens-1.3.0.patch is damaged", e.text.english())
        }
        assertFalse(File(dir, "entrylens-1.3.0.patch").exists())
    }

    @Test
    fun noReleasePublished() {
        val http = FakeHttp()
        http.responses["b/firmware/index.json"] = HttpResponse(404, ByteArray(0))
        try {
            FirmwareDownloads(Files.createTempDirectory("fw").toFile(), http, "b").refresh()
            throw AssertionError("not refused")
        } catch (e: DownloadFailed) {
            assertEquals("no firmware release is published", e.text.english())
        }
    }
}
