// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.english
import io.github.gotthardp.entrylens.nfc.FakeTag
import io.github.gotthardp.entrylens.nfc.Mailbox
import io.github.gotthardp.entrylens.nfc.NearTag
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.runCurrent
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class UploaderTest {
    private val uid = byteArrayOf(1, 2, 3)
    private val patch = ByteArray(5000) { (it * 7).toByte() }
    private val full = ByteArray(3000) { (it * 11).toByte() }
    private val transfer = Transfer("1.1.0", FileEntry("p", 5000, ""), "1.0.0")

    private val connection = Mutex()
    private var lastTag: NearTag? = null
    private var fullImage: ByteArray? = full
    private var view: UploadView? = null
    private val ends = mutableListOf<UploadEnd>()

    private fun TestScope.uploader() = Uploader(
        backgroundScope, StandardTestDispatcher(testScheduler), connection, { lastTag }, { fullImage },
        show = { view = it }, ended = { ends += it },
    )

    private fun Uploader.tap(tag: NearTag) {
        lastTag = tag
        onTag(tag)
    }

    private fun result() = ends.single().result.english()

    @Test
    fun uploadsToTheSensorStillAtThePhone() = runTest {
        val sensor = FakeSensor()
        lastTag = FakeTag(uid, mailbox = sensor)
        uploader().start(transfer, patch, uid)
        assertEquals("Hold the phone to the sensor", view!!.status.english())
        runCurrent()
        assertArrayEquals(patch, sensor.received)
        assertEquals("Updated to 1.1.0. Tap the sensor again when its LED is steady green.", result())
        assertTrue(ends.single().updated)
        assertEquals(patch.size, view!!.sent)
        assertFalse(connection.isLocked)
    }

    @Test
    fun continuesWhenThePhoneComesBack() = runTest {
        val sensor = FakeSensor().apply { loseAfter = 40 }
        val u = uploader()
        lastTag = FakeTag(uid, mailbox = sensor)
        u.start(transfer, patch, uid)
        runCurrent()
        assertEquals("Hold the phone to the sensor again", view!!.status.english())
        assertTrue(view!!.sent in 1 until patch.size)
        assertTrue(ends.isEmpty())

        u.tap(FakeTag(byteArrayOf(9)))
        runCurrent()
        assertEquals("This is another sensor", view!!.status.english())

        u.tap(FakeTag(uid).apply { gone = true })
        runCurrent()
        assertEquals("Hold the phone to the sensor again", view!!.status.english())

        sensor.loseAfter = -1
        u.tap(FakeTag(uid, mailbox = sensor))
        runCurrent()
        assertArrayEquals(patch, sensor.received)
        assertEquals(1, sensor.erases) // the same transfer went on
        assertTrue(ends.single().updated)
    }

    /** Android reports the tag again while the connection to its earlier report still tries. */
    @Test
    fun aNewerReportIsTakenUpWhenTheConnectionEnds() = runTest {
        val sensor = FakeSensor().apply { loseAfter = 40 }
        val u = uploader()
        val again = FakeTag(uid, mailbox = sensor)
        lastTag = FakeTag(uid, mailbox = sensor).apply {
            onClose = {
                sensor.loseAfter = -1
                lastTag = again // reported now, but its own connection finds this one still open
            }
        }
        u.start(transfer, patch, uid)
        runCurrent()
        assertEquals(1, again.opened)
        assertTrue(ends.single().updated)
        assertFalse(connection.isLocked)
    }

    @Test
    fun sendsTheFullImageWhenTheBaseIsWrong() = runTest {
        val sensor = FakeSensor(installed = "0.9.0")
        lastTag = FakeTag(uid, mailbox = sensor)
        uploader().start(transfer, patch, uid)
        runCurrent()
        assertArrayEquals(full, sensor.received)
        assertTrue(view!!.full)
        assertTrue(ends.single().updated)
    }

    @Test
    fun saysWhyItEnded() = runTest {
        val u = uploader()
        fullImage = null
        lastTag = FakeTag(uid, mailbox = FakeSensor(installed = "0.9.0"))
        u.start(transfer, patch, uid)
        runCurrent()
        assertEquals("The sensor refused the update: wrong base version", result())
        assertFalse(ends.single().updated)

        ends.clear()
        lastTag = FakeTag(uid, mailbox = FakeSensor(result = 2))
        u.start(transfer, patch, uid)
        runCurrent()
        assertEquals("The sensor refused the update: wrong hash or signature", result())
        assertArrayEquals(uid, ends.single().uid)
    }

    @Test
    fun aCancelledUploadStopsAndReportsNothing() = runTest {
        val sensor = FakeSensor()
        val u = uploader()
        assertFalse(u.cancel())
        lastTag = FakeTag(uid, mailbox = sensor)
        u.start(transfer, patch, uid)
        assertTrue(u.cancel()) // before the connection opened
        view = null
        runCurrent()
        u.tap(FakeTag(uid, mailbox = sensor))
        runCurrent()
        assertEquals(0, sensor.starts)
        assertNull(view)
        assertTrue(ends.isEmpty())
        assertFalse(connection.isLocked)

        // In the middle: after some messages
        var messages = 0
        val stopping = object : Mailbox by sensor {
            override fun write(message: ByteArray) {
                if (++messages == 10) assertTrue(u.cancel())
                sensor.write(message)
            }
        }
        lastTag = FakeTag(uid, mailbox = stopping)
        u.start(transfer, patch, uid)
        runCurrent()
        assertTrue(messages in 10..11)
        assertTrue(ends.isEmpty())
        assertFalse(connection.isLocked)
    }
}
