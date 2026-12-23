// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInstaller
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.uiText
import java.io.IOException
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

/** The update was not installed: [text] says why, for the user. */
class InstallFailed(val text: UiText) : IOException()

/** Installs a new version of this app; [AppInstaller] on a phone, a fake in tests. */
interface Installer {
    /** Whether the user has allowed this app to install apps. */
    val allowed: Boolean

    /** Opens Android's setting for [allowed]; Android may end the app when it is changed. */
    fun openSetting()

    /**
     * Installs [apk]; [onAsk] is called when Android asks the user to confirm. Returns when the user
     * declined; throws [InstallFailed].
     */
    suspend fun install(apk: ByteArray, onAsk: () -> Unit)
}

/**
 * Installs a new version over this app (android DESIGN.md Section 2). Android accepts only one
 * signed with the same key, and ends the app when it is installed.
 */
class AppInstaller(private val context: Context) : Installer {
    private val installer = context.packageManager.packageInstaller

    override val allowed: Boolean get() = context.packageManager.canRequestPackageInstalls()

    override fun openSetting() {
        context.startActivity(
            Intent(
                Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                Uri.fromParts("package", context.packageName, null),
            ).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
        )
    }

    override suspend fun install(apk: ByteArray, onAsk: () -> Unit) {
        currentCoroutineContext().ensureActive()
        val results = Channel<Intent>(Channel.UNLIMITED)
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context, intent: Intent) {
                results.trySend(intent)
            }
        }
        ContextCompat.registerReceiver(context, receiver, IntentFilter(RESULT), ContextCompat.RECEIVER_NOT_EXPORTED)
        try {
            val id = commit(apk)
            for (result in results) {
                // An earlier session, given up in commit, reports its end too
                if (result.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1) != id) continue
                when (result.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
                    PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                        val question = IntentCompat.getParcelableExtra(result, Intent.EXTRA_INTENT, Intent::class.java)
                            ?: throw InstallFailed(uiText(R.string.app_update_not_asked))
                        context.startActivity(question.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                        onAsk()
                    }
                    PackageInstaller.STATUS_SUCCESS, PackageInstaller.STATUS_FAILURE_ABORTED -> return
                    else -> throw InstallFailed(
                        uiText(
                            R.string.app_update_refused,
                            result.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE).orEmpty(),
                        ),
                    )
                }
            }
        } finally {
            context.unregisterReceiver(receiver)
        }
    }

    /** Hands [apk] to Android, in place of any earlier one; returns the session's id. */
    private fun commit(apk: ByteArray): Int = try {
        installer.mySessions.forEach { installer.abandonSession(it.sessionId) }
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        params.setAppPackageName(context.packageName)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED)
        }
        val id = installer.createSession(params)
        installer.openSession(id).use { session ->
            session.openWrite("app", 0, apk.size.toLong()).use {
                it.write(apk)
                session.fsync(it)
            }
            session.commit(
                PendingIntent.getBroadcast(
                    context, id, Intent(RESULT).setPackage(context.packageName),
                    // Android adds the result to the intent
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0,
                ).intentSender,
            )
        }
        id
    } catch (e: IOException) {
        throw InstallFailed(uiText(R.string.app_update_not_stored))
    }

    private companion object {
        const val RESULT = "io.github.gotthardp.entrylens.INSTALL_RESULT"
    }
}
