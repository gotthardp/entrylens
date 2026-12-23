// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import io.github.gotthardp.entrylens.net.Doorway
import io.github.gotthardp.entrylens.net.LoginCode
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.nfc.SensorTag
import io.github.gotthardp.entrylens.update.AppUpdate
import io.github.gotthardp.entrylens.update.FirmwareIndex
import io.github.gotthardp.entrylens.update.Transfer
import io.github.gotthardp.entrylens.update.UploadView
import io.github.gotthardp.entrylens.update.transferFor

enum class Screen { STARTING, LOGIN, MAIN, UPLOAD }

/** The last sensor read (android DESIGN.md Section 3.2). */
data class TagView(
    val uid: ByteArray,
    /** null if the tag holds no Entrylens TR005 record. */
    val sensor: SensorTag?,
    /** Whether the sensor has power (VCC_ON); null if unknown. */
    val powered: Boolean?,
)

data class UiState(
    val screen: Screen = Screen.STARTING,
    /** The paired server; null before the first pairing. */
    val site: Site? = null,
    val user: String? = null,
    val loginBusy: Boolean = false,
    val loginError: UiText? = null,
    /** The scan failed for want of the camera permission: offer the settings. */
    val cameraDenied: Boolean = false,
    /** The scanned code of a server the app is not paired with, waiting for "Connect?". */
    val confirmCode: LoginCode? = null,
    val reading: Boolean = false,
    /** The tap failed: the phone moved away too soon. */
    val readError: UiText? = null,
    val tag: TagView? = null,
    val rooms: Map<Long, String> = emptyMap(),
    /** null until loaded. */
    val doorways: List<Doorway>? = null,
    val offline: Boolean = false,
    val serverError: UiText? = null,
    val assigning: Boolean = false,
    /** A doorway with another sensor, waiting for "Replace it?". */
    val confirmReplace: Doorway? = null,
    val index: FirmwareIndex? = null,
    /** File names of the index that are downloaded. */
    val downloaded: Set<String> = emptySet(),
    /** Why the last firmware download failed; null after one that succeeded. */
    val downloadError: UiText? = null,
    val appUpdate: AppUpdate? = null,
    /** After an upload, below the firmware's version until the next tap; a failure's stays longer. */
    val result: UiText? = null,
    /** The upload was accepted: no Update button until the next tap. */
    val updated: Boolean = false,
    /** The result says something went wrong (refused, failed, a damaged file). */
    val resultWarning: Boolean = false,
    val upload: UploadView? = null,
) {
    /** The server in messages. */
    val server: String get() = site?.label.orEmpty()

    /** The sensor's doorway on the server. */
    val doorway: Doorway? get() = tag?.sensor?.let { s -> doorways?.find { it.devEui == s.devEui } }

    /** What the Update button would send, if anything. */
    val transfer: Transfer? get() = tag?.sensor?.let { index?.transferFor(it.firmware) }
}
