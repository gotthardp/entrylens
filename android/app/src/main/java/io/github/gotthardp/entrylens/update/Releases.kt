// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.update

import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.net.Http
import io.github.gotthardp.entrylens.nfc.FirmwareState
import io.github.gotthardp.entrylens.uiText
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.util.concurrent.ConcurrentHashMap
import org.json.JSONObject

/** A downloadable file of an index, with what checks the download. */
data class FileEntry(val file: String, val size: Long, val sha256: String)

/** The firmware release index (android DESIGN.md Section 4.1). */
data class FirmwareIndex(
    val version: String,
    val full: FileEntry,
    /** Patches to [version], by the version they apply to. */
    val patches: Map<String, FileEntry>,
) {
    val files: List<FileEntry> get() = listOf(full) + patches.values

    companion object {
        fun parse(json: String): FirmwareIndex {
            val o = JSONObject(json)
            val patches = o.optJSONArray("patches")
            return FirmwareIndex(
                o.getString("version"),
                entry(o.getJSONObject("full")),
                (0 until (patches?.length() ?: 0)).associate { i ->
                    val p = patches!!.getJSONObject(i)
                    p.getString("from") to entry(p)
                },
            )
        }

        private fun entry(o: JSONObject) =
            FileEntry(plainFileName(o.getString("file")), o.getLong("size"), o.getString("sha256").lowercase())
    }
}

/** An index's [name], checked to be only a file name: it becomes a local file or part of a URL. */
internal fun plainFileName(name: String): String {
    require(name.matches(Regex("[A-Za-z0-9._-]+")) && !name.startsWith(".")) { "bad file name $name" }
    return name
}

/**
 * What the Update button sends: a patch from [base], or the full image when [base] is null; the full
 * image of the installed version again when [reinstall].
 */
data class Transfer(val version: String, val file: FileEntry, val base: String?, val reinstall: Boolean = false) {
    val full: Boolean get() = base == null
}

/**
 * The transfer for a sensor whose tag says [installed] (android DESIGN.md Section 3.2): none while
 * it is installing; the full image again when it runs the latest release; the patch from the
 * installed version if the index has it, else the full image, also for a development build and a
 * sensor in recovery.
 */
fun FirmwareIndex.transferFor(installed: FirmwareState): Transfer? = when (installed) {
    FirmwareState.Installing -> null
    is FirmwareState.Version ->
        if (installed.version == version) Transfer(version, full, null, reinstall = true)
        else patches[installed.version]?.let { Transfer(version, it, installed.version) }
            ?: Transfer(version, full, null)
    FirmwareState.NotRunning, FirmwareState.Unknown -> Transfer(version, full, null)
}

/** The download server answered, but the download failed: [text] says why, for the user. */
class DownloadFailed(val text: UiText) : IOException()

/**
 * Downloads [file] of an index from [url] and checks it. Throws [DownloadFailed] when the server
 * answers but the download fails, and a plain IOException when the server cannot be reached.
 */
internal fun Http.download(
    url: String, file: String, sha256: String, onPercent: (Int) -> Unit = {},
): ByteArray {
    val response = get(url, onPercent = onPercent)
    if (response.code != 200) throw DownloadFailed(uiText(R.string.download_file_answered, response.code, file))
    if (sha256(response.body) != sha256) throw DownloadFailed(uiText(R.string.download_file_damaged, file))
    return response.body
}

internal fun sha256(data: ByteArray): String =
    MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }

/**
 * The firmware downloads, kept in [dir] (android DESIGN.md Section 4.2): the index, fetched with
 * its ETag, and every file it lists, checked by size and SHA-256; files no longer listed are
 * deleted. Without a network the last index and files are used.
 */
class FirmwareDownloads(private val dir: File, private val http: Http, private val baseUrl: String) {
    private val indexFile = File(dir, "index.json")
    private val etagFile = File(dir, "index.etag")
    private val refreshing = locks.computeIfAbsent(dir.absoluteFile) { Any() }

    /** The last index fetched, if any. */
    fun cached(): FirmwareIndex? =
        try {
            if (indexFile.exists()) FirmwareIndex.parse(indexFile.readText()) else null
        } catch (e: Exception) {
            null
        }

    /** The file's bytes if it is downloaded and intact. */
    fun read(entry: FileEntry): ByteArray? {
        val f = File(dir, entry.file)
        if (!f.exists() || f.length() != entry.size) return null
        val data = f.readBytes()
        return if (sha256(data) == entry.sha256) data else null
    }

    /** Deletes a file found damaged, so [refresh] downloads it again. */
    fun delete(entry: FileEntry) {
        File(dir, entry.file).delete()
    }

    fun has(entry: FileEntry): Boolean = File(dir, entry.file).let { it.exists() && it.length() == entry.size }

    /**
     * Fetches the index and the files it lists. Throws [DownloadFailed] when the server answers but
     * the download fails, and a plain IOException when the server cannot be reached. One at a time
     * for a [dir], in which two would disturb each other: another one waits, and then finds the
     * files.
     */
    fun refresh(): FirmwareIndex = synchronized(refreshing) {
        dir.mkdirs()
        val cached = cached() // without it, as when the file is damaged, the whole index is needed
        val etag = if (cached != null && etagFile.exists()) etagFile.readText() else null
        val response = http.get("$baseUrl/firmware/index.json", etag)
        val index = when {
            response.code == 304 && cached != null -> cached
            response.code == 200 -> {
                val text = String(response.body, Charsets.UTF_8)
                val parsed = try {
                    FirmwareIndex.parse(text)
                } catch (e: Exception) {
                    throw DownloadFailed(uiText(R.string.download_index_damaged))
                }
                write(indexFile, response.body)
                if (response.etag != null) write(etagFile, response.etag.toByteArray())
                else etagFile.delete()
                parsed
            }
            response.code == 404 -> throw DownloadFailed(uiText(R.string.download_no_release))
            else -> throw DownloadFailed(uiText(R.string.download_answered, response.code))
        }
        for (entry in index.files) {
            if (has(entry)) continue
            val data = http.download("$baseUrl/firmware/${entry.file}", entry.file, entry.sha256)
            if (data.size.toLong() != entry.size) {
                throw DownloadFailed(uiText(R.string.download_file_damaged, entry.file))
            }
            write(File(dir, entry.file), data)
        }
        val listed = index.files.map { it.file }.toSet() + setOf(indexFile.name, etagFile.name)
        dir.listFiles()?.filter { it.name !in listed }?.forEach { it.delete() }
        index
    }

    private fun write(f: File, data: ByteArray) {
        val tmp = File(f.parentFile, f.name + ".tmp")
        tmp.writeBytes(data)
        if (!tmp.renameTo(f)) throw DownloadFailed(uiText(R.string.download_not_stored, f.name))
    }

    private companion object {
        /** By directory, as a new login to the same server makes another instance for it. */
        val locks = ConcurrentHashMap<File, Any>()
    }
}
