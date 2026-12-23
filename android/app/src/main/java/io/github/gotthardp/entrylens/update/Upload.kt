// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.nfc.LinkLost
import io.github.gotthardp.entrylens.nfc.Mailbox
import io.github.gotthardp.entrylens.nfc.St25dv
import io.github.gotthardp.entrylens.nfc.u8
import io.github.gotthardp.entrylens.uiText
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** The update messages (firmware DESIGN.md Section 4.7.2), little-endian. */
object Messages {
    const val START: Byte = 0x01
    const val DATA: Byte = 0x02
    const val START_ANSWER = 0x81
    const val RESULT = 0x82
    const val VERSION_LENGTH = 32
    const val DATA_HEADER = 5
    const val MESSAGE_MAX = 249 // Android's 253-byte NFC-V request less the Write Message overhead
    const val DATA_MAX = MESSAGE_MAX - DATA_HEADER

    /** Start: transfer ID, patch size, new version, base version (null for a full image). */
    fun start(id: Int, size: Int, version: String, base: String?): ByteArray =
        le(1 + 4 + 4 + 2 * VERSION_LENGTH).put(START).putInt(id).putInt(size)
            .put(padded(version)).put(padded(base ?: "")).array()

    fun data(offset: Int, chunk: ByteArray): ByteArray =
        le(DATA_HEADER + chunk.size).put(DATA).putInt(offset).put(chunk).array()

    private fun padded(version: String): ByteArray {
        val bytes = version.toByteArray(Charsets.US_ASCII)
        require(bytes.size <= VERSION_LENGTH) { "version $version is too long" }
        return bytes.copyOf(VERSION_LENGTH)
    }

    private fun le(size: Int) = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)

    fun u32(bytes: ByteArray, at: Int) =
        ByteBuffer.wrap(bytes, at, 4).order(ByteOrder.LITTLE_ENDIAN).int
}

/** Why the sensor refused a Start or a transfer, as the app shows it. */
fun startStatusText(status: Int): UiText = when (status) {
    1 -> uiText(R.string.refused_base)
    2 -> uiText(R.string.refused_too_large)
    3 -> uiText(R.string.refused_memory)
    else -> uiText(R.string.refused_status, status)
}

fun resultStatusText(status: Int): UiText = when (status) {
    1 -> uiText(R.string.refused_patch)
    2 -> uiText(R.string.refused_signature)
    3 -> uiText(R.string.refused_memory)
    else -> uiText(R.string.refused_status, status)
}

/** How one connection's part of an upload ended. */
sealed interface Outcome {
    /** The sensor accepted the image; it restarts to install it. */
    data object Accepted : Outcome

    /** The sensor refused the patch's base version: send the full image instead. */
    data object WrongBase : Outcome

    /** The sensor refused the update. */
    data class Refused(val reason: UiText) : Outcome

    /** The phone left the sensor: continue on the next connection. */
    data object Lost : Outcome

    /** The sensor stopped taking part, e.g. it restarted. */
    data class Failed(val reason: UiText) : Outcome
}

/**
 * One update of one sensor, across connections (firmware DESIGN.md Section 4.7.2). Each
 * connection sends a Start with the same transfer ID; the sensor answers where to continue.
 */
class Upload(
    val patch: ByteArray,
    val version: String,
    /** The installed version the patch applies to; null for a full image. */
    val base: String?,
    val transferId: Int,
    private val nanoTime: () -> Long = System::nanoTime,
) {
    /** The bytes the sensor has, as far as the phone knows. */
    @Volatile
    var sent = 0
        private set

    /** Runs the upload on one connection. [progress] is called after each message. */
    fun run(mailbox: Mailbox, maxMessage: Int, progress: () -> Unit = {}): Outcome {
        val chunkMax = minOf(Messages.DATA_MAX, maxMessage - Messages.DATA_HEADER)
        if (chunkMax < 16) {
            return Outcome.Failed(uiText(R.string.failed_message_size, maxMessage))
        }
        return try {
            transfer(mailbox, chunkMax, progress)
        } catch (e: LinkLost) {
            Outcome.Lost
        } catch (e: Timeout) {
            Outcome.Failed(e.text)
        } catch (e: IOException) {
            Outcome.Failed(uiText(R.string.failed_nfc, e.message.orEmpty())) // an error response
        }
    }

    private class Timeout(val text: UiText) : Exception()

    private fun transfer(mailbox: Mailbox, chunkMax: Int, progress: () -> Unit): Outcome {
        waitReady(mailbox)
        send(mailbox, Messages.start(transferId, patch.size, version, base))
        val start = answer(mailbox, Messages.START_ANSWER, ANSWER_WAIT_NS)
        if (start.size < 6) return Outcome.Failed(uiText(R.string.failed_answer))
        when (val status = start.u8(1)) {
            0 -> {}
            1 -> return Outcome.WrongBase
            else -> return Outcome.Refused(startStatusText(status))
        }
        sent = Messages.u32(start, 2)
        if (sent < 0 || sent >= patch.size) return Outcome.Failed(uiText(R.string.failed_offset, sent))
        progress()

        while (true) {
            val n = minOf(chunkMax, patch.size - sent)
            send(mailbox, Messages.data(sent, patch.copyOfRange(sent, sent + n)))
            val last = sent + n == patch.size
            if (last) break
            sent += n
            progress()
        }
        val result = answer(mailbox, Messages.RESULT, ANSWER_WAIT_NS)
        sent = patch.size
        progress()
        return when (val status = result.u8(1)) {
            0 -> Outcome.Accepted
            else -> Outcome.Refused(resultStatusText(status))
        }
    }

    /**
     * Waits for the mailbox to be enabled and empty: an answer left from a lost connection is read
     * and dropped, a message the sensor has not read yet is waited for.
     *
     * The sensor enables the mailbox only once, when it starts, but any phone can turn it off. One
     * that stays off is turned on here, not at once: the sensor keeps it off while it writes its
     * version into the tag.
     */
    private fun waitReady(mailbox: Mailbox) {
        val since = nanoTime()
        while (true) {
            val ctrl = mailbox.control()
            val waited = nanoTime() - since
            when {
                ctrl and St25dv.MB_EN == 0 -> if (waited > ENABLE_AFTER_NS) enable(mailbox)
                ctrl and St25dv.HOST_PUT_MSG != 0 -> mailbox.read()
                ctrl and St25dv.RF_PUT_MSG == 0 -> return
            }
            if (waited > READY_WAIT_NS) {
                throw Timeout(
                    uiText(
                        if (ctrl and St25dv.MB_EN == 0) R.string.failed_not_ready
                        else R.string.failed_not_responding,
                    ),
                )
            }
        }
    }

    private fun enable(mailbox: Mailbox) {
        try {
            mailbox.enable()
        } catch (e: St25dv.ErrorResponse) {
            // Refused: the wait ends with "not ready"
        }
    }

    /**
     * Writes a message at once, without checking the mailbox first, which was about 10 % faster in
     * the throughput test; while the sensor has not read the previous message the tag refuses it,
     * and it is written again once the mailbox is free.
     */
    private fun send(mailbox: Mailbox, message: ByteArray) {
        var refusals = 0
        while (true) {
            try {
                mailbox.write(message)
                return
            } catch (e: St25dv.ErrorResponse) {
                mailbox.stats.refused++
                if (++refusals > MAX_REFUSALS) throw Timeout(uiText(R.string.failed_refusals))
            }
            waitFree(mailbox)
        }
    }

    private fun waitFree(mailbox: Mailbox) {
        val until = nanoTime() + FREE_WAIT_NS
        while (true) {
            val ctrl = mailbox.control()
            if (ctrl and St25dv.MB_EN == 0) throw Timeout(uiText(R.string.failed_mailbox_off))
            if (ctrl and St25dv.HOST_PUT_MSG != 0) mailbox.read() // not expected: dropped
            else if (ctrl and St25dv.RF_PUT_MSG == 0) return
            if (nanoTime() > until) throw Timeout(uiText(R.string.failed_not_responding))
        }
    }

    /** Waits for the sensor's answer of [type]. */
    private fun answer(mailbox: Mailbox, type: Int, waitNs: Long): ByteArray {
        val until = nanoTime() + waitNs
        while (true) {
            val ctrl = mailbox.control()
            if (ctrl and St25dv.MB_EN == 0) throw Timeout(uiText(R.string.failed_mailbox_off))
            if (ctrl and St25dv.HOST_PUT_MSG != 0) {
                val message = mailbox.read()
                if (message.size >= 2 && message.u8(0) == type) return message
            }
            if (nanoTime() > until) throw Timeout(uiText(R.string.failed_no_answer))
        }
    }

    private companion object {
        const val READY_WAIT_NS = 3_000_000_000L
        const val ENABLE_AFTER_NS = 2_000_000_000L
        const val MAX_REFUSALS = 20 // in a row, each after the mailbox was seen free
        const val FREE_WAIT_NS = 2_000_000_000L
        // A new transfer's Start erases about 1 s; the Result checks the image in about 1 s
        const val ANSWER_WAIT_NS = 5_000_000_000L
    }
}
