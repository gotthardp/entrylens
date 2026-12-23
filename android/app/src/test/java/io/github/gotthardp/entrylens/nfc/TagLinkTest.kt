// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import java.io.IOException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

class TagLinkTest {
    private var requests = 0

    private fun link(answer: () -> ByteArray) =
        TagLink(St25dv { requests++; answer() }, superseded = { false })

    @Test
    fun repeatsAnUnansweredRequest() {
        val link = link { if (requests < 3) throw IOException("lost") else byteArrayOf(0, 0x08) }
        assertEquals(0x08, link.energyHarvestingControl())
        assertEquals(3, requests)
    }

    @Test
    fun givesUpAnOutdatedTagAtOnce() {
        val link = link { whileCurrent { throw SecurityException("Tag is out of date") } }
        assertThrows(LinkLost::class.java) { link.energyHarvestingControl() }
        assertEquals(1, requests)
    }
}
