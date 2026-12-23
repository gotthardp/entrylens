// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.nfc.LinkStats
import io.github.gotthardp.entrylens.nfc.NearTag
import io.github.gotthardp.entrylens.nfc.OpenTag
import io.github.gotthardp.entrylens.uiText
import java.io.IOException
import kotlin.random.Random
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.job
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex

/** An upload's progress, as the upload screen shows it. */
data class UploadView(
    val version: String,
    val full: Boolean,
    val reinstall: Boolean,
    val sent: Int,
    val total: Int,
    val kbPerSecond: Double,
    val secondsLeft: Int?,
    val status: UiText,
    val stats: LinkStats,
)

/** How an upload to the tag [uid] ended: [updated] when the sensor accepted it. */
class UploadEnd(val uid: ByteArray, val result: UiText, val updated: Boolean)

/**
 * The firmware upload in progress (android DESIGN.md Section 3.3): one [Upload] over as many
 * connections as it takes, as the phone may leave the sensor and come back.
 *
 * [start], [onTag] and [cancel] return at once; the connections run on [io]. [show] and [ended] are
 * called from there, never for an upload that was cancelled or has ended.
 */
class Uploader(
    private val scope: CoroutineScope,
    private val io: CoroutineDispatcher,
    /** Held while connected to a tag: one connection at a time in the app. */
    private val connection: Mutex,
    /** The last tag Android reported; a connection to an earlier one gives up. */
    private val lastTag: () -> NearTag?,
    /** The full image, for a sensor that refuses the patch's base version; null without one. */
    private val fullImage: () -> ByteArray?,
    private val show: (UploadView) -> Unit,
    private val ended: (UploadEnd) -> Unit,
) {
    /** Changed under [lock] only, as the main thread and a connection both use it. */
    private inner class Run(val transfer: Transfer, val uid: ByteArray, var upload: Upload) {
        val job = SupervisorJob(scope.coroutineContext.job)
        val stats = LinkStats()
        var status = uiText(R.string.upload_status_tap)
        var activeNs = 0L // time with the phone at the sensor in earlier connections
        var moved = 0L // bytes sent in all connections
    }

    private val lock = Any()
    private var run: Run? = null

    /** Starts uploading [patch] to the sensor with the tag [uid], in place of any other upload. */
    fun start(transfer: Transfer, patch: ByteArray, uid: ByteArray) {
        cancel()
        val r = Run(transfer, uid, Upload(patch, transfer.version, transfer.base, Random.nextInt()))
        synchronized(lock) { run = r }
        publish(r)
        // The phone is usually still at the sensor: Android reports a tag only once
        lastTag()?.takeIf { it.uid.contentEquals(uid) }?.let { connect(r, it) }
    }

    /** Android has reported [tag]. */
    fun onTag(tag: NearTag) {
        val r = synchronized(lock) { run } ?: return
        if (tag.uid.contentEquals(r.uid)) connect(r, tag)
        else publish(r, status = uiText(R.string.upload_status_other_sensor))
    }

    /** Stops the upload; false if there is none. */
    fun cancel(): Boolean {
        val r = synchronized(lock) { run.also { run = null } } ?: return false
        r.job.cancel()
        return true
    }

    private fun connect(r: Run, tag: NearTag) {
        scope.launch(io + r.job) {
            // The connection that has it looks for a newer tag when it ends
            if (!connection.tryLock()) return@launch
            val lost = try {
                tag.open({ lastTag() !== tag }, r.stats).use { transfer(r, it, coroutineContext.job) }
            } catch (e: IOException) {
                true // the phone had left before the connection opened
            } finally {
                connection.unlock()
            }
            if (!lost) return@launch
            publish(r, status = uiText(R.string.upload_status_tap_again))
            val newer = lastTag()
            if (newer != null && newer !== tag && newer.uid.contentEquals(r.uid)) connect(r, newer)
        }
    }

    /** One connection's part of the upload; true if the link was lost before its end. */
    private fun transfer(r: Run, tag: OpenTag, job: Job): Boolean {
        val since = System.nanoTime()
        var lastSent = r.upload.sent
        publish(r, 0L, uiText(R.string.upload_status_sending))
        try {
            while (true) {
                val outcome = r.upload.run(tag, minOf(Messages.MESSAGE_MAX, tag.maxMessage)) {
                    job.ensureActive()
                    val sent = r.upload.sent
                    synchronized(lock) { r.moved += maxOf(sent - lastSent, 0) }
                    lastSent = sent
                    publish(r, System.nanoTime() - since)
                }
                val version = r.transfer.version
                when (outcome) {
                    Outcome.Accepted -> end(
                        r, updated = true,
                        uiText(
                            if (r.transfer.reinstall) R.string.upload_reinstalled else R.string.upload_updated,
                            version,
                        ),
                    )
                    Outcome.WrongBase -> {
                        // The sensor runs another version than its tag said: the full image
                        val full = if (r.upload.base != null) fullImage() else null
                        if (full != null) {
                            synchronized(lock) { r.upload = Upload(full, version, null, Random.nextInt()) }
                            lastSent = 0
                            continue
                        }
                        end(r, updated = false, uiText(R.string.upload_refused, uiText(R.string.refused_base)))
                    }
                    is Outcome.Refused -> end(r, updated = false, uiText(R.string.upload_refused, outcome.reason))
                    is Outcome.Failed -> end(r, updated = false, uiText(R.string.upload_failed, outcome.reason))
                    Outcome.Lost -> return true
                }
                return false
            }
        } finally {
            synchronized(lock) { r.activeNs += System.nanoTime() - since }
        }
    }

    /** Ends [r] if it is still the current upload. */
    private fun end(r: Run, updated: Boolean, result: UiText) = synchronized(lock) {
        if (run === r) {
            run = null
            r.job.complete()
            ended(UploadEnd(r.uid, result, updated))
        }
    }

    /**
     * Shows [r]'s progress if it is still the current upload, with a new [status] if there is one;
     * [connectionNs] is the current connection's time.
     */
    private fun publish(r: Run, connectionNs: Long = 0L, status: UiText? = null) = synchronized(lock) {
        if (run === r) {
            if (status != null) r.status = status
            val activeS = (r.activeNs + connectionNs) / 1e9
            val rate = if (activeS > 0.5) r.moved / activeS else 0.0
            val total = r.upload.patch.size
            show(
                UploadView(
                    r.transfer.version, r.upload.base == null, r.transfer.reinstall, r.upload.sent, total,
                    rate / 1024, if (rate > 0) ((total - r.upload.sent) / rate).toInt() else null,
                    r.status, r.stats.copy(),
                ),
            )
        }
    }
}
