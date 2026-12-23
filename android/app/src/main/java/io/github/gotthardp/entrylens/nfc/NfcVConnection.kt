// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import android.nfc.tech.NfcV
import java.io.Closeable
import java.io.IOException

/** An NfcV connection on which a tag that Android has given up is a lost link, not a crash. */
class NfcVConnection(private val nfcV: NfcV) : Closeable {
    val maxTransceiveLength: Int get() = nfcV.maxTransceiveLength

    fun connect() = whileCurrent { nfcV.connect() }

    fun transceive(request: ByteArray): ByteArray = whileCurrent { nfcV.transceive(request) }

    override fun close() {
        try {
            whileCurrent { nfcV.close() }
        } catch (e: IOException) {
            // The tag is gone, and the connection with it
        }
    }
}

/**
 * Runs [request]. Since Android 13, every call for a tag that left the field or was reported again
 * since, close() included, throws a SecurityException ("Tag is out of date"): then [LinkLost].
 */
internal fun <T> whileCurrent(request: () -> T): T =
    try {
        request()
    } catch (e: SecurityException) {
        throw LinkLost(e.message)
    }
