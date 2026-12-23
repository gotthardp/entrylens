// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import java.io.IOException

/**
 * ISO 15693 commands of the ST25DV04KC used by the app, from the ST25DVxxKC datasheet (DS13519).
 *
 * Requests are non-addressed with the high data rate flag, as only one tag is in the field. That
 * saves the 8-byte UID in each request, which counts against the phone's transceive limit.
 * [transceive] sends one request and returns the response, or throws IOException (for example
 * android.nfc.TagLostException) when no response arrives.
 */
class St25dv(private val transceive: (ByteArray) -> ByteArray) {

    /** The tag answered with the error flag set. */
    class ErrorResponse(val code: Int) : IOException("tag error 0x%02X".format(code))

    /** Reads [count] blocks (1..256) from [first] (0..255). */
    fun readBlocks(first: Int, count: Int): ByteArray =
        request(byteArrayOf(FLAGS, CMD_READ_MULTIPLE_BLOCKS, first.toByte(), (count - 1).toByte()))

    /** MB_CTRL_Dyn: [MB_EN], [HOST_PUT_MSG], [RF_PUT_MSG] and others. */
    fun mailboxControl(): Int = readDynConfig(REG_MB_CTRL_DYN)

    /** EH_CTRL_Dyn: [VCC_ON] tells whether the sensor has power, which the mailbox needs. */
    fun energyHarvestingControl(): Int = readDynConfig(REG_EH_CTRL_DYN)

    /** Sets [MB_EN], which needs no password; the register's other bits are read-only. */
    fun enableMailbox() {
        request(byteArrayOf(FLAGS, CMD_WRITE_DYN_CONFIG, MFG_ST, REG_MB_CTRL_DYN, MB_EN.toByte()))
    }

    private fun readDynConfig(register: Byte): Int {
        val r = request(byteArrayOf(FLAGS, CMD_READ_DYN_CONFIG, MFG_ST, register))
        if (r.isEmpty()) throw IOException("no register value") // not a genuine tag
        return r.u8(0)
    }

    /**
     * The NDEF message area of user memory (firmware DESIGN.md Section 2.3): the first 8 bytes, and
     * as many more as their NDEF TLV says; only the 8 bytes if the tag is not formatted as ours.
     */
    fun readUserMemory(): ByteArray {
        val head = readBlocks(0, 2)
        val length = SensorTag.messageLength(head) ?: return head
        val blocks = minOf((length + BLOCK_SIZE - 1) / BLOCK_SIZE, USER_BLOCKS)
        var memory = head
        var block = 2
        while (block < blocks) {
            val count = minOf(READ_BLOCKS, blocks - block)
            memory += readBlocks(block, count)
            block += count
        }
        return memory
    }

    /** Writes a message of 1..[MAILBOX_SIZE] bytes to the mailbox (fast transfer mode). */
    fun writeMessage(data: ByteArray) {
        require(data.size in 1..MAILBOX_SIZE)
        request(byteArrayOf(FLAGS, CMD_WRITE_MESSAGE, MFG_ST, (data.size - 1).toByte()) + data)
    }

    /** Reads the whole message in the mailbox: pointer 0 with byte count 0 returns all of it. */
    fun readMessage(): ByteArray = request(byteArrayOf(FLAGS, CMD_READ_MESSAGE, MFG_ST, 0, 0))

    /** Sends [command] and returns the response without its flags byte. */
    private fun request(command: ByteArray): ByteArray {
        val r = transceive(command)
        if (r.isEmpty()) throw IOException("empty response")
        if (r.u8(0) and 0x01 != 0) throw ErrorResponse(if (r.size > 1) r.u8(1) else -1)
        return r.copyOfRange(1, r.size)
    }

    companion object {
        const val FLAGS: Byte = 0x02 // high data rate, non-addressed
        const val MFG_ST: Byte = 0x02

        const val CMD_READ_MULTIPLE_BLOCKS: Byte = 0x23
        const val CMD_WRITE_MESSAGE: Byte = 0xAA.toByte()
        const val CMD_READ_MESSAGE: Byte = 0xAC.toByte()
        const val CMD_READ_DYN_CONFIG: Byte = 0xAD.toByte()
        const val CMD_WRITE_DYN_CONFIG: Byte = 0xAE.toByte()

        const val REG_EH_CTRL_DYN: Byte = 0x02
        const val VCC_ON = 0x08

        const val REG_MB_CTRL_DYN: Byte = 0x0D
        const val MB_EN = 0x01
        const val HOST_PUT_MSG = 0x02
        const val RF_PUT_MSG = 0x04

        /** Error code also for a command while the tag's I2C side is busy. */
        const val ERROR_NO_INFO = 0x0F

        const val MAILBOX_SIZE = 256

        const val BLOCK_SIZE = 4
        const val USER_BLOCKS = 128 // ST25DV04KC: 512 bytes
        const val READ_BLOCKS = 32 // per Read Multiple Blocks, well within the phone's limit

        /** Bytes a Write Message request adds to the message. */
        const val WRITE_MESSAGE_OVERHEAD = 4
    }
}
