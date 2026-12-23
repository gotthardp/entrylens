// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import android.nfc.Tag
import android.nfc.tech.NfcV
import java.io.Closeable
import java.io.IOException

/** A tag as Android reported it; the phone may have left it since. [AndroidTag], or a fake in tests. */
interface NearTag {
    val uid: ByteArray

    /** Connects; IOException if the phone has left. For [superseded] see [TagLink]. */
    fun open(superseded: () -> Boolean, stats: LinkStats = LinkStats()): OpenTag
}

/** A connection to a tag. */
interface OpenTag : Mailbox, Closeable {
    /** The longest mailbox message the phone can write. */
    val maxMessage: Int

    fun readUserMemory(): ByteArray

    /** EH_CTRL_Dyn, with [St25dv.VCC_ON]. */
    fun energyHarvestingControl(): Int
}

class AndroidTag(private val tag: Tag) : NearTag {
    override val uid: ByteArray get() = tag.id

    override fun open(superseded: () -> Boolean, stats: LinkStats): OpenTag {
        val nfcV = NfcVConnection(NfcV.get(tag) ?: throw IOException("not an NFC-V tag"))
        try {
            nfcV.connect()
        } catch (e: IOException) {
            nfcV.close()
            throw e
        }
        val link = TagLink(St25dv(nfcV::transceive), superseded, stats)
        return object : OpenTag, Mailbox by link, Closeable by nfcV {
            override val maxMessage = nfcV.maxTransceiveLength - St25dv.WRITE_MESSAGE_OVERHEAD
            override fun readUserMemory() = link.readUserMemory()
            override fun energyHarvestingControl() = link.energyHarvestingControl()
        }
    }
}
