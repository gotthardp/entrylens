// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL

class HttpResponse(
    val code: Int,
    val body: ByteArray,
    val etag: String? = null,
    /** Set-Cookie headers. */
    val cookies: List<String> = emptyList(),
    val retryAfter: String? = null,
)

/** The HTTP the app needs; [UrlHttp] on a phone, a fake in tests. */
interface Http {
    /**
     * GET, with If-None-Match when [etag] is given; [onPercent] is told how much of the body has
     * arrived, if the server says its size. Throws IOException when unreachable.
     */
    fun get(url: String, etag: String? = null, onPercent: (Int) -> Unit = {}): HttpResponse

    /** [method] with a JSON body (or none). Throws IOException when unreachable. */
    fun send(method: String, url: String, json: String?): HttpResponse
}

/**
 * HttpURLConnection with what the server needs from the app (server DESIGN.md "Access control"):
 * `Origin` with the server's address on every request, and the session cookie that [cookie]
 * holds, as `name=value`.
 */
class UrlHttp(private val origin: String, private val cookie: () -> String? = { null }) : Http {

    override fun get(url: String, etag: String?, onPercent: (Int) -> Unit): HttpResponse =
        request("GET", url, null, etag, onPercent)

    override fun send(method: String, url: String, json: String?): HttpResponse =
        request(method, url, json, null)

    private fun request(
        method: String, url: String, json: String?, etag: String?, onPercent: (Int) -> Unit = {},
    ): HttpResponse {
        val c = URL(url).openConnection() as HttpURLConnection
        try {
            c.requestMethod = method
            c.connectTimeout = TIMEOUT_MS
            c.readTimeout = TIMEOUT_MS
            c.instanceFollowRedirects = false
            c.useCaches = false
            c.setRequestProperty("Origin", origin)
            cookie()?.let { c.setRequestProperty("Cookie", it) }
            etag?.let { c.setRequestProperty("If-None-Match", it) }
            if (json != null) {
                c.doOutput = true
                c.setRequestProperty("Content-Type", "application/json")
                c.outputStream.use { it.write(json.toByteArray(Charsets.UTF_8)) }
            }
            val code = c.responseCode
            val stream = if (code >= 400) c.errorStream else c.inputStream
            val body = stream?.use { read(it, c.contentLengthLong, onPercent) } ?: ByteArray(0)
            return HttpResponse(
                code, body, c.getHeaderField("ETag"),
                c.headerFields.entries.filter { it.key.equals("Set-Cookie", ignoreCase = true) }
                    .flatMap { it.value },
                c.getHeaderField("Retry-After"),
            )
        } finally {
            c.disconnect()
        }
    }

    /** Reads [stream] to its end; [size] is -1 if unknown. */
    private fun read(stream: InputStream, size: Long, onPercent: (Int) -> Unit): ByteArray {
        val body = ByteArrayOutputStream(maxOf(size, 0).toInt())
        val buffer = ByteArray(64 * 1024)
        while (true) {
            val n = stream.read(buffer)
            if (n < 0) return body.toByteArray()
            body.write(buffer, 0, n)
            if (size > 0) onPercent((body.size() * 100L / size).toInt())
        }
    }

    private companion object {
        const val TIMEOUT_MS = 15_000

        init {
            // The desktop JDK drops Origin as a restricted header unless allowed, before its
            // HttpURLConnection is first used (the unit tests); Android's does not restrict it.
            System.setProperty("sun.net.http.allowRestrictedHeaders", "true")
        }
    }
}
