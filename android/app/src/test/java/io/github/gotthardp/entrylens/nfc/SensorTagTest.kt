// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SensorTagTest {
    private val tr005 = "LW:D0:0000000000000000:AC1F09FFFE2C9CA4:FFFF0001:C21EB"

    @Test
    fun tr005ChecksumAndDevEui() {
        // Checksum example from TR005
        val example = "LW:D0:1122334455667788:AABBCCDDEEFF0011:AABB1122:OAABBCCDDEEFF:SYYWWNNNNNN:PFOOBAR"
        assertEquals(0xAF2C, Tr005.crc16Modbus(example.toByteArray()))
        assertEquals("AC1F09FFFE2C9CA4", Tr005.devEui(tr005))
        assertNull(Tr005.devEui(tr005.replace("C21EB", "C21EC")))
        assertNull(Tr005.devEui(tr005.replace("AC1F", "AC1E")))
        assertNull(Tr005.devEui("Firmware 1.0.0"))
    }

    @Test
    fun threeRecords() {
        val t = SensorTag.parse(
            tagMemory(tr005, tagRecord("Firmware", "1.3.0-2-g1a2b3c4", 41), tagRecord("Bootloader", "1.0.0", 43)),
        )!!
        assertEquals("AC1F09FFFE2C9CA4", t.devEui)
        assertEquals(FirmwareState.Version("1.3.0-2-g1a2b3c4"), t.firmware)
        assertEquals("1.0.0", t.bootloader)
    }

    @Test
    fun firmwareStates() {
        fun state(value: String) =
            SensorTag.parse(tagMemory(tr005, tagRecord("Firmware", value, 41), "Bootloader".padEnd(43)))!!
        assertEquals(FirmwareState.Installing, state("installing").firmware)
        assertEquals(FirmwareState.NotRunning, state("not running").firmware)
        assertEquals(FirmwareState.Unknown, state("").firmware)
        assertNull(state("").bootloader)
    }

    @Test
    fun firstBoardsHaveOnlyTheIdentity() {
        val t = SensorTag.parse(tagMemory(tr005))!!
        assertEquals(FirmwareState.Unknown, t.firmware)
        assertNull(t.bootloader)
    }

    @Test
    fun otherTagsAreNotOurs() {
        assertNull(SensorTag.parse(ByteArray(64)))
        assertNull(SensorTag.parse(tagMemory("hello")))
        val t = tagMemory(tr005)
        assertNull(SensorTag.parse(t.copyOf(30))) // cut short
    }

    @Test
    fun messageLengthFromTheHead() {
        val t = tagMemory(tr005)
        assertEquals(6 + t.u8(5) + 1, SensorTag.messageLength(t.copyOf(8)))
        assertNull(SensorTag.messageLength(ByteArray(8)))
    }

    private fun ByteArray.u8(i: Int) = this[i].toInt() and 0xFF
}
