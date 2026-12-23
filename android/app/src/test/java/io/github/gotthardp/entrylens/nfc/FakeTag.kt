// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import java.io.IOException

/** A tag's memory as the firmware's NfcTag_Build writes it (firmware Board/nfc_tag.c). */
internal fun tagMemory(vararg texts: String): ByteArray {
    val records = texts.mapIndexed { r, text ->
        val payload = byteArrayOf(0x02, 'e'.code.toByte(), 'n'.code.toByte()) + text.toByteArray()
        val header = 0x11 or (if (r == 0) 0x80 else 0) or (if (r == texts.size - 1) 0x40 else 0)
        byteArrayOf(header.toByte(), 1, payload.size.toByte(), 'T'.code.toByte()) + payload
    }.fold(ByteArray(0)) { a, b -> a + b }
    return byteArrayOf(0xE1.toByte(), 0x43, 0x40, 0x01, 0x03, records.size.toByte()) + records +
        byteArrayOf(0xFE.toByte()) + ByteArray(20)
}

internal fun tagRecord(prefix: String, value: String, length: Int) = "$prefix $value".padEnd(length)

/** A tag report whose connections reach [mailbox] and [memory]. */
internal class FakeTag(
    override val uid: ByteArray,
    private val memory: ByteArray = ByteArray(0),
    private val mailbox: Mailbox? = null,
) : NearTag {
    /** The phone has left: a connection does not open. */
    var gone = false
    var opened = 0

    /** Called when a connection closes. */
    var onClose: () -> Unit = {}

    override fun open(superseded: () -> Boolean, stats: LinkStats): OpenTag {
        opened++
        if (gone) throw IOException("gone")
        return object : OpenTag, Mailbox by (mailbox ?: NoMailbox) {
            override val maxMessage = 249
            override fun readUserMemory() = memory
            override fun energyHarvestingControl() = St25dv.VCC_ON
            override fun close() = onClose()
        }
    }

    private object NoMailbox : Mailbox {
        override val stats = LinkStats()
        override fun control() = throw LinkLost("no mailbox")
        override fun enable() = throw LinkLost("no mailbox")
        override fun write(message: ByteArray) = throw LinkLost("no mailbox")
        override fun read() = throw LinkLost("no mailbox")
    }
}
