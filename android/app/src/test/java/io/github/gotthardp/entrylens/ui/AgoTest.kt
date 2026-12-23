// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.ui

import io.github.gotthardp.entrylens.english
import org.junit.Assert.assertEquals
import org.junit.Test

class AgoTest {
    @Test
    fun saysHowLongAgo() {
        for ((seconds, text) in listOf(
            -5L to "0 s ago", 59L to "59 s ago", 60L to "1 min ago", 3599L to "59 min ago",
            3600L to "1 h ago", 86399L to "23 h ago", 86400L to "1 day ago", 2 * 86400L - 1 to "1 day ago",
            2 * 86400L to "2 days ago",
        )) {
            assertEquals(text, ago(seconds).english())
        }
    }
}
