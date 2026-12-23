// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import com.sun.net.httpserver.HttpServer
import java.net.InetAddress
import java.net.InetSocketAddress
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class UrlHttpTest {
    @Test
    fun tellsTheDownloadsProgress() {
        val data = ByteArray(1_000_000) { it.toByte() }
        val server = HttpServer.create(InetSocketAddress(InetAddress.getLoopbackAddress(), 0), 0)
        server.createContext("/") { x ->
            x.sendResponseHeaders(200, data.size.toLong())
            x.responseBody.use { it.write(data) }
        }
        server.start()
        try {
            val url = "http://127.0.0.1:${server.address.port}"
            val percents = mutableListOf<Int>()
            assertArrayEquals(data, UrlHttp(url).get("$url/x") { percents += it }.body)
            assertEquals(100, percents.last())
            assertEquals(percents.sorted(), percents)
            assertTrue("in steps: $percents", percents.first() < 50)
        } finally {
            server.stop(0)
        }
    }
}
