package dev.armrecomp.launcher.setup

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.StatFs
import android.provider.Settings
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.security.MessageDigest
import org.json.JSONArray
import org.json.JSONObject

object SetupStorageManager {
    enum class StorageKind(val id: String, val label: String) {
        INTERNAL("internal", "Internal storage (recommended)"),
        SD_APP("sd_app", "SD card (app folder)"),
        CUSTOM("custom", "Custom folder")
    }

    data class StorageTarget(
        val kind: StorageKind,
        val path: String,
        val availableBytes: Long,
        val isFat32Likely: Boolean
    )

    data class QuickCheckPart(
        val name: String,
        val size: Long,
        val mtime: Long,
        val sampleSha256: String
    )

    private const val PREFS = "armrecomp_storage_prefs"
    private const val KEY_KIND = "storage_kind"
    private const val KEY_PATH = "storage_path"
    private const val KEY_CHECK_UPDATES = "check_updates_on_start"
    const val FAT32_CHUNK_BYTES = 4_000_000_000L // 4,000,000,000 B (< 4 GiB FAT32 limit)

    fun hasAllFilesAccess(): Boolean =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            true
        }

    fun allFilesAccessIntent(context: Context): Intent =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Intent(
                Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:${context.packageName}")
            )
        } else {
            Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:${context.packageName}"))
        }

    fun detectTargets(context: Context): List<StorageTarget> {
        val list = mutableListOf<StorageTarget>()
        val internalDir = File(context.filesDir, "game-data")
        list += StorageTarget(
            kind = StorageKind.INTERNAL,
            path = internalDir.absolutePath,
            availableBytes = freeBytes(context.filesDir),
            isFat32Likely = false
        )

        val externals = context.getExternalFilesDirs(null)
        if (externals.size > 1 && externals[1] != null) {
            val sdDir = File(externals[1], "game-data")
            list += StorageTarget(
                kind = StorageKind.SD_APP,
                path = sdDir.absolutePath,
                availableBytes = freeBytes(externals[1]),
                isFat32Likely = detectFat32(externals[1])
            )
        }
        return list
    }

    fun getSelectedTarget(context: Context): StorageTarget {
        val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val kindId = prefs.getString(KEY_KIND, StorageKind.INTERNAL.id) ?: StorageKind.INTERNAL.id
        val kind = StorageKind.values().firstOrNull { it.id == kindId } ?: StorageKind.INTERNAL
        val defaultPath = File(context.filesDir, "game-data").absolutePath
        val path = prefs.getString(KEY_PATH, defaultPath) ?: defaultPath
        val dir = File(path)
        return StorageTarget(
            kind = kind,
            path = path,
            availableBytes = freeBytes(dir.parentFile ?: context.filesDir),
            isFat32Likely = detectFat32(dir.parentFile ?: context.filesDir)
        )
    }

    fun saveSelectedTarget(context: Context, kind: StorageKind, chosenDir: File): StorageTarget {
        val targetDir = if (kind == StorageKind.CUSTOM && chosenDir.exists() &&
            (chosenDir.list()?.isNotEmpty() == true) && chosenDir.name != "ARMRecomp"
        ) {
            File(chosenDir, "ARMRecomp")
        } else {
            chosenDir
        }
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY_KIND, kind.id)
            .putString(KEY_PATH, targetDir.absolutePath)
            .apply()
        return getSelectedTarget(context)
    }

    fun isUpdateCheckEnabled(context: Context): Boolean =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getBoolean(KEY_CHECK_UPDATES, true)

    fun setUpdateCheckEnabled(context: Context, enabled: Boolean) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putBoolean(KEY_CHECK_UPDATES, enabled)
            .apply()
    }

    fun freeBytes(dir: File): Long = try {
        var probe: File? = dir
        while (probe != null && !probe.exists()) probe = probe.parentFile
        StatFs((probe ?: dir).absolutePath).availableBytes
    } catch (_: Exception) {
        -1L
    }

    fun detectFat32(dir: File): Boolean = try {
        val stat = StatFs(dir.absolutePath)
        // FAT32 volumes report total capacity <= 32 GiB on standard SD cards
        stat.totalBytes in 1L..(32L * 1024L * 1024L * 1024L)
    } catch (_: Exception) {
        false
    }

    fun checkAvailability(context: Context): Pair<Boolean, String> {
        val target = getSelectedTarget(context)
        val dir = File(target.path)
        if (target.kind == StorageKind.CUSTOM && !hasAllFilesAccess()) {
            return false to "All files access is off. Allow All files access to continue."
        }
        if (target.kind != StorageKind.INTERNAL && !dir.exists()) {
            val root = dir.parentFile
            if (root == null || !root.exists() || !root.canRead()) {
                return false to "Game data is on ${target.path}, which isn't available."
            }
        }
        val manifest = File(dir, "quick_check.json")
        if (!manifest.exists()) {
            return false to "Game data has not been set up on ${target.kind.label}."
        }
        return if (verifyQuickCheck(dir)) {
            true to "Ready (${target.kind.label})"
        } else {
            false to "Game data changed or is incomplete. Re-verify or run setup again."
        }
    }

    fun writeQuickCheck(gameDataDir: File, files: List<File>) {
        val arr = JSONArray()
        for (file in files.sortedBy { it.name }) {
            if (!file.isFile) continue
            val obj = JSONObject()
            obj.put("name", file.name)
            obj.put("size", file.length())
            obj.put("mtime", file.lastModified())
            obj.put("sampleSha256", sampleFileHash(file))
            arr.put(obj)
        }
        File(gameDataDir, "quick_check.json").writeText(arr.toString(2))
    }

    fun verifyQuickCheck(gameDataDir: File): Boolean = try {
        val file = File(gameDataDir, "quick_check.json")
        if (!file.isFile) return false
        val arr = JSONArray(file.readText())
        if (arr.length() == 0) return false
        for (i in 0 until arr.length()) {
            val obj = arr.getJSONObject(i)
            val target = File(gameDataDir, obj.getString("name"))
            if (!target.isFile) return false
            if (target.length() != obj.getLong("size")) return false
            if (target.lastModified() != obj.getLong("mtime")) return false
            if (sampleFileHash(target) != obj.getString("sampleSha256")) return false
        }
        true
    } catch (_: Exception) {
        false
    }

    fun sampleFileHash(file: File): String {
        val digest = MessageDigest.getInstance("SHA-256")
        val len = file.length()
        val sampleSize = 64 * 1024
        val buf = ByteArray(sampleSize)
        RandomAccessFile(file, "r").use { raf ->
            val offsets = listOf(0L, (len / 2L).coerceAtLeast(0L), (len - sampleSize).coerceAtLeast(0L)).distinct()
            for (off in offsets) {
                raf.seek(off)
                val n = raf.read(buf)
                if (n > 0) digest.update(buf, 0, n)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    fun moveGameData(
        context: Context,
        newKind: StorageKind,
        newDir: File,
        onProgress: (Int, String) -> Unit
    ): Result<StorageTarget> = runCatching {
        val current = getSelectedTarget(context)
        val oldDir = File(current.path)
        require(oldDir.isDirectory) { "No existing game data found to move." }
        val resolvedNew = if (newKind == StorageKind.CUSTOM && newDir.exists() &&
            (newDir.list()?.isNotEmpty() == true) && newDir.name != "ARMRecomp"
        ) File(newDir, "ARMRecomp") else newDir

        require(oldDir.canonicalPath != resolvedNew.canonicalPath) { "Source and destination folders are identical." }
        val files = oldDir.walkTopDown().filter { it.isFile }.toList()
        val totalBytes = files.sumOf { it.length() }.coerceAtLeast(1L)
        val free = freeBytes(resolvedNew.parentFile ?: resolvedNew)
        require(free < 0 || free > totalBytes + 256L * 1024L * 1024L) {
            "Not enough free space at destination (need ${totalBytes / (1024 * 1024)} MiB)."
        }

        val stagingDir = File(resolvedNew.parentFile ?: resolvedNew, ".${resolvedNew.name}.moving")
        if (stagingDir.exists()) stagingDir.deleteRecursively()
        stagingDir.mkdirs()

        var copied = 0L
        val buf = ByteArray(1024 * 1024)
        for (src in files) {
            val rel = src.relativeTo(oldDir).path
            val dst = File(stagingDir, rel)
            dst.parentFile?.mkdirs()
            FileInputStream(src).use { input ->
                FileOutputStream(dst).use { output ->
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        output.write(buf, 0, n)
                        copied += n
                        onProgress(((copied * 90L) / totalBytes).toInt().coerceIn(0, 90), "Copying $rel…")
                    }
                }
            }
            require(dst.length() == src.length()) { "Size mismatch after copying $rel" }
        }

        onProgress(95, "Verifying destination copy…")
        val movedFiles = stagingDir.walkTopDown().filter { it.isFile && it.name != "quick_check.json" }.toList()
        writeQuickCheck(stagingDir, movedFiles)
        require(verifyQuickCheck(stagingDir)) { "Destination verification failed." }

        if (resolvedNew.exists()) resolvedNew.deleteRecursively()
        require(stagingDir.renameTo(resolvedNew)) { "Could not finalize moved folder." }

        val updated = saveSelectedTarget(context, newKind, resolvedNew)
        onProgress(99, "Removing old copy…")
        oldDir.deleteRecursively()
        onProgress(100, "Move complete.")
        updated
    }
}
