// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import java.io.IOException

/** The phone has left the tag: it stayed silent for longer than the link waits, or Android gave it up. */
class LinkLost(message: String?) : IOException(message)

/** The tag's mailbox as the update protocol uses it; [TagLink] on a phone, a fake in tests. */
interface Mailbox {
    /** MB_CTRL_Dyn, waiting while the sensor uses the tag's I2C side. */
    fun control(): Int

    /** Turns the mailbox on; [St25dv.ErrorResponse] if the tag refuses. */
    fun enable()

    /** Writes a message; [St25dv.ErrorResponse] if the mailbox still holds one. */
    fun write(message: ByteArray)

    /** Reads the message in the mailbox, waiting while the sensor uses the tag's I2C side. */
    fun read(): ByteArray

    /** Mailbox checks, refused messages and resends so far, for debug builds. */
    val stats: LinkStats
}

data class LinkStats(var checks: Int = 0, var refused: Int = 0, var resends: Int = 0)

/**
 * St25dv commands on one connection, made robust against the NFC link:
 *
 * - A request without a response, TagLostException included, is repeated for up to 1.5 s, then
 *   [LinkLost] is thrown:
 *   Android reports a tag again only after its presence check has found it gone, which a tag still
 *   in the field passes, so giving up the connection early would wait for seconds. It gives up at
 *   once when [superseded] says that Android has reported the tag again.
 * - Error 0Fh, which the tag answers while the sensor uses its I2C side, is waited out for up to
 *   2 s (DS13519 Section 5.3).
 */
class TagLink(
    private val st: St25dv,
    private val superseded: () -> Boolean,
    override val stats: LinkStats = LinkStats(),
) : Mailbox {

    override fun control(): Int {
        stats.checks++
        return notBusy { st.mailboxControl() }
    }

    override fun enable() = notBusy { st.enableMailbox() }

    override fun write(message: ByteArray) = retrying { st.writeMessage(message) }

    override fun read(): ByteArray = notBusy { st.readMessage() }

    fun energyHarvestingControl(): Int = notBusy { st.energyHarvestingControl() }

    fun readUserMemory(): ByteArray = notBusy { st.readUserMemory() }

    fun <T> retrying(request: () -> T): T {
        var since = 0L
        while (true) {
            try {
                return request()
            } catch (e: St25dv.ErrorResponse) {
                throw e
            } catch (e: LinkLost) {
                throw e
            } catch (e: IOException) {
                stats.resends++
                val now = System.nanoTime()
                if (since == 0L) since = now
                if (now - since > RECOVER_NS || superseded()) throw LinkLost(e.message)
                Thread.sleep(RETRY_PAUSE_MS)
            }
        }
    }

    fun <T> notBusy(request: () -> T): T {
        val until = System.nanoTime() + BUSY_WAIT_NS
        while (true) {
            try {
                return retrying(request)
            } catch (e: St25dv.ErrorResponse) {
                if (e.code != St25dv.ERROR_NO_INFO || System.nanoTime() > until) throw e
            }
        }
    }

    private companion object {
        const val RECOVER_NS = 1_500_000_000L
        const val RETRY_PAUSE_MS = 10L
        const val BUSY_WAIT_NS = 2_000_000_000L
    }
}
