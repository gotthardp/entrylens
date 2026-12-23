// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.camera2.CameraManager
import android.nfc.NfcAdapter
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat

enum class NfcState { ON, OFF, MISSING }

/**
 * NFC reader mode while [activity] is in front, between [resume] and [pause]: it keeps other apps
 * and the system's NDEF handling away from the tag. [onTag] is called on a binder thread.
 *
 * Android refuses or ends reader mode without telling the app, so it is requested again when:
 * - NFC was turned off and on;
 * - a camera was closed: many phones stop NFC while one is open, and after the QR code scanner it
 *   closes only when the activity is in front again.
 */
class TagReader(private val activity: Activity, private val onTag: (NearTag) -> Unit) {
    var state by mutableStateOf(NfcState.ON)
        private set

    private val adapter: NfcAdapter? = NfcAdapter.getDefaultAdapter(activity)
    private val cameras = activity.getSystemService(CameraManager::class.java)
    private val handler = Handler(Looper.getMainLooper())
    private val requestAgain = Runnable { request() }

    private val nfcChanged = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = request()
    }

    private val cameraChanged = object : CameraManager.AvailabilityCallback() {
        private val open = mutableSetOf<String>()

        override fun onCameraUnavailable(cameraId: String) {
            open += cameraId
        }

        override fun onCameraAvailable(cameraId: String) {
            // Also called for every closed camera when registered
            if (open.remove(cameraId)) handler.postDelayed(requestAgain, CAMERA_CLOSED_MS)
        }
    }

    fun resume() {
        ContextCompat.registerReceiver(
            activity, nfcChanged, IntentFilter(NfcAdapter.ACTION_ADAPTER_STATE_CHANGED),
            ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        cameras.registerAvailabilityCallback(cameraChanged, handler)
        request()
    }

    fun pause() {
        activity.unregisterReceiver(nfcChanged)
        cameras.unregisterAvailabilityCallback(cameraChanged)
        handler.removeCallbacks(requestAgain)
        adapter?.disableReaderMode(activity)
    }

    private fun request() {
        state = when {
            adapter == null -> NfcState.MISSING
            !adapter.isEnabled -> NfcState.OFF
            else -> NfcState.ON
        }
        // The default presence check delay (125 ms) matters: Android polls for tags again only
        // after a presence check has found the last tag gone, and it pauses the checks during
        // transceives anyway. The platform sound helps find the spot.
        adapter?.enableReaderMode(
            activity, { onTag(AndroidTag(it)) },
            NfcAdapter.FLAG_READER_NFC_V or NfcAdapter.FLAG_READER_SKIP_NDEF_CHECK, null,
        )
    }

    private companion object {
        /** Android reports a closed camera some milliseconds before it starts NFC again. */
        const val CAMERA_CLOSED_MS = 300L
    }
}
