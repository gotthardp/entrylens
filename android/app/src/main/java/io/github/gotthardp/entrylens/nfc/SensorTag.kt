// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

/** What the firmware record says (firmware DESIGN.md Section 2.3.2). */
sealed interface FirmwareState {
    data class Version(val version: String) : FirmwareState

    /** The bootloader is installing a new image. */
    data object Installing : FirmwareState

    /** The bootloader waits for an image over NFC. */
    data object NotRunning : FirmwareState

    /** No version written yet: blank, or a tag without the version records. */
    data object Unknown : FirmwareState
}

/**
 * The contents of an Entrylens sensor's NFC tag (firmware DESIGN.md Section 2.3): an NDEF message
 * of Text records, the TR005 identity and the firmware and bootloader versions.
 */
data class SensorTag(
    val devEui: String,
    val firmware: FirmwareState,
    /** The bootloader's version; null when not written yet. */
    val bootloader: String?,
) {
    companion object {
        private const val CC_MAGIC = 0xE1
        private const val TLV_NDEF = 0x03
        private const val FIRMWARE = "Firmware"
        private const val BOOTLOADER = "Bootloader"

        /**
         * How many bytes of user memory hold the NDEF message, from the first 8 bytes (capability
         * container and NDEF TLV header); null if the tag is not formatted as ours.
         */
        fun messageLength(head: ByteArray): Int? {
            if (head.size < 6 || head.u8(0) != CC_MAGIC || head.u8(4) != TLV_NDEF ||
                head.u8(5) == 0xFF
            ) return null
            return 6 + head.u8(5) + 1 // CC, TLV header, message, terminator
        }

        /** Parses the tag memory; null unless it holds a valid Entrylens TR005 record. */
        fun parse(memory: ByteArray): SensorTag? {
            val texts = textRecords(memory) ?: return null
            val devEui = texts.firstNotNullOfOrNull(Tr005::devEui) ?: return null
            val firmware = texts.firstNotNullOfOrNull { value(it, FIRMWARE) }
            val bootloader = texts.firstNotNullOfOrNull { value(it, BOOTLOADER) }
            val state = when (firmware) {
                null, "" -> FirmwareState.Unknown
                "installing" -> FirmwareState.Installing
                "not running" -> FirmwareState.NotRunning
                else -> FirmwareState.Version(firmware)
            }
            return SensorTag(devEui, state, bootloader?.ifEmpty { null })
        }

        /** "<prefix> <value>" padded with spaces gives the value; null for another record. */
        private fun value(text: String, prefix: String): String? =
            if (text == prefix || text.startsWith("$prefix ")) text.substring(prefix.length).trim()
            else null

        /** The texts of the NDEF message's Text records; null if the memory is not ours. */
        fun textRecords(memory: ByteArray): List<String>? {
            val total = messageLength(memory) ?: return null
            if (total > memory.size) return null
            val end = total - 1
            var i = 6
            val texts = mutableListOf<String>()
            while (i < end) {
                val header = memory.u8(i)
                if (header and SR == 0 || i + 3 > end) return null
                val typeLength = memory.u8(i + 1)
                val payloadLength = memory.u8(i + 2)
                val idLength = if (header and IL != 0) memory.u8(i + 3) else 0
                i += 3 + if (header and IL != 0) 1 else 0
                val payload = i + typeLength + idLength
                if (payload + payloadLength > end) return null
                if (header and TNF_MASK == TNF_WELL_KNOWN && typeLength == 1 &&
                    memory[i] == 'T'.code.toByte() && payloadLength >= 1
                ) {
                    val text = payload + 1 + (memory.u8(payload) and 0x3F)
                    if (text <= payload + payloadLength) {
                        texts += String(memory, text, payload + payloadLength - text, Charsets.UTF_8)
                    }
                }
                i = payload + payloadLength
                if (header and ME != 0) break
            }
            return texts
        }

        private const val ME = 0x40
        private const val SR = 0x10
        private const val IL = 0x08
        private const val TNF_MASK = 0x07
        private const val TNF_WELL_KNOWN = 1
    }
}

/** LoRa Alliance TR005 device identification string, `LW:D0:<JoinEUI>:<DevEUI>:...:C<CRC>`. */
object Tr005 {
    /** The DevEUI, 16 upper-case hex digits; null unless text is a TR005 string with a valid CRC. */
    fun devEui(text: String): String? {
        if (!text.startsWith("LW:D0:")) return null
        val check = text.lastIndexOf(":C")
        if (check < 0 || text.length != check + 6) return null
        val crc = text.substring(check + 2).toIntOrNull(16) ?: return null
        if (crc != crc16Modbus(text.substring(0, check).toByteArray(Charsets.US_ASCII))) return null
        val fields = text.substring(0, check).split(':')
        val eui = fields.getOrNull(3) ?: return null
        return if (eui.length == 16 && eui.all { it in '0'..'9' || it in 'A'..'F' }) eui else null
    }

    fun crc16Modbus(data: ByteArray): Int {
        var crc = 0xFFFF
        for (b in data) {
            crc = crc xor (b.toInt() and 0xFF)
            repeat(8) { crc = if (crc and 1 != 0) (crc ushr 1) xor 0xA001 else crc ushr 1 }
        }
        return crc
    }
}
