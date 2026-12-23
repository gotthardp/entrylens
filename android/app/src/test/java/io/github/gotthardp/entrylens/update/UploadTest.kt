// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.english
import io.github.gotthardp.entrylens.nfc.LinkLost
import io.github.gotthardp.entrylens.nfc.Mailbox
import io.github.gotthardp.entrylens.nfc.St25dv
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class UploadTest {
    private val patch = ByteArray(5000) { (it * 7).toByte() }

    /** A clock that advances 1 ms per reading, so timeouts end the waits quickly. */
    private fun clock(): () -> Long {
        var t = 0L
        return { t += 1_000_000; t }
    }

    private fun upload(base: String? = "1.0.0", id: Int = 42) =
        Upload(patch, "1.1.0", base, id, clock())

    @Test
    fun startMessageLayout() {
        val m = Messages.start(0x01020304, 1000, "1.1.0", null)
        assertEquals(73, m.size)
        assertArrayEquals(byteArrayOf(1, 4, 3, 2, 1, 0xE8.toByte(), 3, 0, 0), m.copyOf(9))
        assertEquals("1.1.0", String(m, 9, 5))
        assertTrue(m.copyOfRange(41, 73).all { it == 0.toByte() })
        assertEquals(5 + 3, Messages.data(7, byteArrayOf(1, 2, 3)).size)
    }

    @Test
    fun wholeUploadOnOneConnection() {
        val sensor = FakeSensor()
        val u = upload()
        assertEquals(Outcome.Accepted, u.run(sensor, 249))
        assertArrayEquals(patch, sensor.received)
        assertEquals(patch.size, u.sent)
        assertEquals(1, sensor.erases)
        // Written without checking first: the fake reads a message only at the next check
        assertTrue(sensor.stats.refused > 0)
    }

    @Test
    fun aTagThatKeepsRefusingEndsTheUpload() {
        val sensor = FakeSensor()
        val refusing = object : Mailbox by sensor {
            override fun write(message: ByteArray) = throw St25dv.ErrorResponse(0x0F)
        }
        assertEquals("the tag refuses the messages", (upload().run(refusing, 249) as Outcome.Failed).reason.english())
    }

    @Test
    fun messagesFitThePhonesLimit() {
        val sensor = FakeSensor()
        var sizes = mutableListOf<Int>()
        val limited = object : Mailbox by sensor {
            override fun write(message: ByteArray) {
                sizes += message.size
                sensor.write(message)
            }
        }
        assertEquals(Outcome.Accepted, upload().run(limited, 100))
        assertTrue(sizes.all { it <= 100 })
        assertArrayEquals(patch, sensor.received)
    }

    @Test
    fun continuesWhereTheSensorGotToAfterALostLink() {
        val sensor = FakeSensor()
        val u = upload()
        sensor.loseAfter = 40
        assertEquals(Outcome.Lost, u.run(sensor, 249))
        val partial = sensor.received.size
        assertTrue(partial in 1 until patch.size)
        sensor.loseAfter = -1
        assertEquals(Outcome.Accepted, u.run(sensor, 249))
        assertArrayEquals(patch, sensor.received)
        assertEquals(1, sensor.erases) // the same transfer: no new erase
        assertEquals(2, sensor.starts)
    }

    @Test
    fun aLostResultIsAskedForAgain() {
        val sensor = FakeSensor()
        val u = upload()
        // Lost just when the Result would be read: everything has arrived
        var lostAtResult = false
        val flaky = object : Mailbox by sensor {
            override fun read(): ByteArray {
                if (!lostAtResult && sensor.done) {
                    lostAtResult = true
                    throw LinkLost("gone")
                }
                return sensor.read()
            }
        }
        assertEquals(Outcome.Lost, u.run(flaky, 249))
        assertEquals(Outcome.Accepted, u.run(flaky, 249))
        assertEquals(1, sensor.erases)
        assertArrayEquals(patch, sensor.received)
    }

    @Test
    fun aWrongBaseAndARefusal() {
        assertEquals(Outcome.WrongBase, upload(base = "0.9.0").run(FakeSensor(), 249))
        val refused = upload().run(FakeSensor(result = 2), 249) as Outcome.Refused
        assertEquals("wrong hash or signature", refused.reason.english())
        assertEquals(Outcome.Accepted, upload(base = null).run(FakeSensor(), 249))
    }

    @Test
    fun aSensorThatIsNotReadyOrHangs() {
        val off = FakeSensor().apply { enabled = false; phoneMayEnable = false }
        assertEquals("the sensor is not ready for updates", (upload().run(off, 249) as Outcome.Failed).reason.english())
        val hung = FakeSensor().apply { reading = false }
        assertEquals("the sensor does not answer", (upload().run(hung, 249) as Outcome.Failed).reason.english())
    }

    /** Another phone turned the mailbox off; the sensor itself enables it only when it starts. */
    @Test
    fun aMailboxThatStaysOffIsTurnedOn() {
        val sensor = FakeSensor().apply { enabled = false }
        assertEquals(Outcome.Accepted, upload().run(sensor, 249))
        assertEquals(1, sensor.enables)
        assertArrayEquals(patch, sensor.received)
    }

    /** The sensor has just started, and must not be disturbed while it writes the tag. */
    @Test
    fun aMailboxTheSensorEnablesItselfIsLeftToIt() {
        val sensor = FakeSensor().apply { enabled = false }
        var now = 0L
        val starting = object : Mailbox by sensor {
            override fun control(): Int {
                now += 10_000_000
                if (now >= 1_900_000_000) sensor.enabled = true
                return sensor.control()
            }
        }
        val u = Upload(patch, "1.1.0", "1.0.0", 42) { now }
        assertEquals(Outcome.Accepted, u.run(starting, 249))
        assertEquals(0, sensor.enables)
    }

    @Test
    fun anAnswerLeftFromALostLinkIsDropped() {
        val sensor = FakeSensor()
        val u = upload()
        sensor.loseAfter = 3 // lost after the Start was written and answered, before reading it
        assertEquals(Outcome.Lost, u.run(sensor, 249))
        sensor.loseAfter = -1
        assertEquals(Outcome.Accepted, u.run(sensor, 249))
        assertArrayEquals(patch, sensor.received)
    }
}
