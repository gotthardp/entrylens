// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.net

import java.io.IOException

/** Answers from a map of URL to response; records the requests. */
class FakeHttp : Http {
    val responses = mutableMapOf<String, HttpResponse>()
    val requests = mutableListOf<String>()
    val bodies = mutableListOf<String?>()

    /** The session cookie each request was sent with. */
    val cookies = mutableListOf<String?>()
    var offline = false

    /** Called with each request ("GET url") before its answer: what happens while it is under way. */
    var during: (String) -> Unit = {}

    override fun get(url: String, etag: String?, onPercent: (Int) -> Unit): HttpResponse {
        requests += "GET $url" + (etag?.let { " $it" } ?: "")
        during("GET $url")
        return answer(url)
    }

    override fun send(method: String, url: String, json: String?): HttpResponse {
        requests += "$method $url"
        bodies += json
        during("$method $url")
        return answer(url)
    }

    /** The same server, for requests with [cookie]. */
    fun with(cookie: () -> String?): Http = object : Http {
        override fun get(url: String, etag: String?, onPercent: (Int) -> Unit): HttpResponse {
            cookies += cookie()
            return this@FakeHttp.get(url, etag, onPercent)
        }

        override fun send(method: String, url: String, json: String?): HttpResponse {
            cookies += cookie()
            return this@FakeHttp.send(method, url, json)
        }
    }

    private fun answer(url: String): HttpResponse {
        if (offline) throw IOException("offline")
        return responses[url] ?: HttpResponse(404, ByteArray(0))
    }
}

fun ok(body: String, etag: String? = null, cookies: List<String> = emptyList()) =
    HttpResponse(200, body.toByteArray(), etag, cookies)
