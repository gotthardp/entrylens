// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.nfc.LinkLost
import io.github.gotthardp.entrylens.nfc.LinkStats
import io.github.gotthardp.entrylens.nfc.Mailbox
import io.github.gotthardp.entrylens.nfc.St25dv

/**
 * A sensor as the firmware's Board/fw_receive.c behaves: it reads a message at the next mailbox
 * check after it was written, and answers a Start and the last Data.
 */
internal class FakeSensor(
    val installed: String = "1.0.0",
    val result: Int = 0,
) : Mailbox {
    override val stats = LinkStats()
    var enabled = true

    /** Whether the tag lets the phone enable the mailbox. */
    var phoneMayEnable = true
    var enables = 0
    private var rfMessage: ByteArray? = null // from the phone, not read yet
    private var hostMessage: ByteArray? = null // the answer, not read yet

    var id = 0
    var size = 0
    var received = ByteArray(0)
    var done = false
    var lastOffset = 0
    var starts = 0
    var erases = 0

    /** Operations left before the link is lost; negative: never. */
    var loseAfter = -1

    /** Whether the sensor reads messages; false: it hangs. */
    var reading = true

    private fun operation() {
        if (loseAfter == 0) throw LinkLost("gone")
        if (loseAfter > 0) loseAfter--
    }

    override fun control(): Int {
        operation()
        stats.checks++
        if (reading) rfMessage?.let { rfMessage = null; process(it) }
        var ctrl = if (enabled) St25dv.MB_EN else 0
        if (hostMessage != null) ctrl = ctrl or St25dv.HOST_PUT_MSG
        if (rfMessage != null) ctrl = ctrl or St25dv.RF_PUT_MSG
        return ctrl
    }

    override fun enable() {
        operation()
        enables++
        if (!phoneMayEnable) throw St25dv.ErrorResponse(0x0F)
        enabled = true
    }

    override fun write(message: ByteArray) {
        operation()
        if (rfMessage != null || hostMessage != null) throw St25dv.ErrorResponse(0x0F)
        rfMessage = message
    }

    override fun read(): ByteArray {
        operation()
        return hostMessage!!.also { hostMessage = null }
    }

    private fun process(m: ByteArray) {
        when (m[0]) {
            Messages.START -> {
                starts++
                val base = String(m, 41, 32, Charsets.US_ASCII).trimEnd('\u0000')
                val newId = Messages.u32(m, 1)
                val newSize = Messages.u32(m, 5)
                if (base.isNotEmpty() && base != installed) return answerStart(1, 0)
                if (newSize == size && newId == id && size > 0) {
                    return answerStart(0, if (done) lastOffset else received.size)
                }
                erases++
                id = newId
                size = newSize
                received = ByteArray(0)
                done = false
                answerStart(0, 0)
            }
            Messages.DATA -> {
                val offset = Messages.u32(m, 1)
                val n = m.size - 5
                if (done) {
                    if (offset + n == size) hostMessage = byteArrayOf(0x82.toByte(), result.toByte())
                    return
                }
                if (offset != received.size || n > size - received.size) return
                received += m.copyOfRange(5, m.size)
                if (received.size == size) {
                    done = true
                    lastOffset = offset
                    hostMessage = byteArrayOf(0x82.toByte(), result.toByte())
                }
            }
        }
    }

    private fun answerStart(status: Int, offset: Int) {
        hostMessage = byteArrayOf(
            0x81.toByte(), status.toByte(),
            offset.toByte(), (offset shr 8).toByte(), (offset shr 16).toByte(), (offset shr 24).toByte(),
        )
    }
}
