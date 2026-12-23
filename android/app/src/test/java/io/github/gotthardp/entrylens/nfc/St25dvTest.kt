// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import java.io.IOException
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

class St25dvTest {
    private val sent = mutableListOf<ByteArray>()

    private fun tag(vararg response: Int) = St25dv { sent += it; bytes(*response) }

    @Test
    fun writeMessageSendsLengthMinusOne() {
        tag(0x00).writeMessage(ByteArray(256) { it.toByte() })
        val r = sent.single()
        assertArrayEquals(bytes(0x02, 0xAA, 0x02, 0xFF), r.copyOfRange(0, 4))
        assertEquals(4 + 256, r.size)
        assertEquals(St25dv.WRITE_MESSAGE_OVERHEAD, r.size - 256)
    }

    @Test
    fun mailboxControlReadsRegister0D() {
        assertEquals(0x85, tag(0x00, 0x85).mailboxControl())
        assertArrayEquals(bytes(0x02, 0xAD, 0x02, 0x0D), sent.single())
    }

    @Test
    fun enableMailboxWritesRegister0D() {
        tag(0x00).enableMailbox()
        assertArrayEquals(bytes(0x02, 0xAE, 0x02, 0x0D, 0x01), sent.single())
    }

    @Test
    fun readMessageAsksForTheWholeMessage() {
        assertArrayEquals(bytes(0x31, 0x32), tag(0x00, 0x31, 0x32).readMessage())
        assertArrayEquals(bytes(0x02, 0xAC, 0x02, 0x00, 0x00), sent.single())
    }

    @Test
    fun readBlocksSendsCountMinusOne() {
        tag(0x00, 1, 2, 3, 4).readBlocks(first = 8, count = 32)
        assertArrayEquals(bytes(0x02, 0x23, 8, 31), sent.single())
    }

    @Test(expected = St25dv.ErrorResponse::class)
    fun errorFlagThrows() {
        tag(0x01, 0x0F).writeMessage(byteArrayOf(1))
    }

    /** A forged tag may answer anything: an IOException, which the app expects, not a crash. */
    @Test
    fun anAnswerWithoutTheRegisterIsAnIoException() {
        assertThrows(IOException::class.java) { tag(0x00).mailboxControl() }
        assertThrows(IOException::class.java) { tag().energyHarvestingControl() }
    }

    private fun bytes(vararg b: Int) = ByteArray(b.size) { b[it].toByte() }
}
