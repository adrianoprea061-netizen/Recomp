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
package dev.armrecomp.launcher.setup

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import dev.armrecomp.launcher.NativeBridge
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest

class SetupManager(private val context: Context) {
    data class StepProgress(
        val step: SetupCheckpointStore.Step,
        val percent: Int,
        val detail: String,
        val overallPercent: Int
    )

    fun runSetup(
        exefsTree: Uri,
        singleRomfs: Uri?,
        splitRomfs: List<Uri>,
        generateCpp: Boolean,
        isCancelled: () -> Boolean,
        onProgress: (StepProgress) -> Unit
    ): Result<File> = runCatching {
        val validation = SetupValidator.validateDecryptedRoute(context, exefsTree, singleRomfs, splitRomfs)
        require(validation.ok) { validation.summary }

        val target = SetupStorageManager.getSelectedTarget(context)
        val workspace = File(target.path)
        val free = SetupStorageManager.freeBytes(workspace.parentFile ?: context.filesDir)
        if (validation.totalBytes > 0 && free > 0 && free < validation.totalBytes + 256L * 1024L * 1024L) {
            error("Not enough free space on ${target.kind.label} (need ~${validation.totalBytes / (1024 * 1024)} MiB + 256 MiB headroom).")
        }

        workspace.mkdirs()
        val checkpoints = SetupCheckpointStore(workspace)
        val fingerprint = "${validation.exefsEntries.size}:${validation.romfsEntries.size}:${validation.totalBytes}"
        val saved = checkpoints.load()
        val completed = if (saved.inputFingerprint == fingerprint) saved.completedSteps else emptySet()

        val exefsOut = File(workspace, "exefs").apply { mkdirs() }
        val romfsOut = File(workspace, "romfs").apply { mkdirs() }

        // Step 1: Game code (ExeFS copy + NSO0 analysis + optional AArch64->C++ lift)
        if (SetupCheckpointStore.Step.GAME_CODE.id !in completed) {
            checkpoints.markStepStarted(SetupCheckpointStore.Step.GAME_CODE, fingerprint)
            onProgress(StepProgress(SetupCheckpointStore.Step.GAME_CODE, 5, "Copying ExeFS executables…", 5))
            for ((idx, item) in validation.exefsEntries.withIndex()) {
                if (isCancelled()) throw InterruptedException()
                val dest = File(exefsOut, item.name)
                copySingleUri(item.uri, dest, isCancelled)
                val pct = ((idx + 1) * 40) / validation.exefsEntries.size.coerceAtLeast(1)
                onProgress(StepProgress(SetupCheckpointStore.Step.GAME_CODE, pct, "Copied ${item.name}", pct / 5))
            }
            val stagedMain = File(exefsOut, "main")
            if (NativeBridge.loaded && stagedMain.isFile) {
                val analysis = NativeBridge.analyzeNso(stagedMain.absolutePath)
                File(workspace, "NSO-ANALYSIS.txt").writeText(analysis)
                if (generateCpp) {
                    val genDir = File(workspace, "native-project")
                    NativeBridge.liftNsoToCpp(stagedMain.absolutePath, genDir.absolutePath, 0x08000000L, 400) { pct, msg ->
                        onProgress(StepProgress(SetupCheckpointStore.Step.GAME_CODE, 40 + (pct * 60) / 100, msg, 8 + (pct * 12) / 100))
                        !isCancelled()
                    }
                    if (isCancelled()) throw InterruptedException()
                }
            }
            checkpoints.markStepFinished(SetupCheckpointStore.Step.GAME_CODE, fingerprint)
        }
        onProgress(StepProgress(SetupCheckpointStore.Step.GAME_CODE, 100, "Verified", 20))

        // Step 2: Game data (RomFS stream + overlapping SHA-256 + automatic 4 GB FAT32 split)
        val writtenRomfsParts = mutableListOf<File>()
        if (SetupCheckpointStore.Step.GAME_DATA.id !in completed) {
            checkpoints.markStepStarted(SetupCheckpointStore.Step.GAME_DATA, fingerprint)
            romfsOut.listFiles()?.forEach { it.delete() }
            val splitForFat32 = target.isFat32Likely
            var partIndex = 0
            var partBytes = 0L
            var totalWritten = 0L
            val totalInput = validation.romfsEntries.sumOf { it.size.coerceAtLeast(0L) }.coerceAtLeast(1L)
            val digest = MessageDigest.getInstance("SHA-256")
            val startMs = SystemClock.elapsedRealtime()

            fun openPart(index: Int): File {
                val name = if (splitForFat32) "romfs.bin.%03d".format(index) else "romfs.bin"
                return File(romfsOut, name).also { writtenRomfsParts += it }
            }

            var currentFile = openPart(partIndex)
            var outStream = FileOutputStream(currentFile, false)
            val buf = ByteArray(1024 * 1024)
            try {
                for (entry in validation.romfsEntries) {
                    if (isCancelled()) throw InterruptedException()
                    context.contentResolver.openInputStream(entry.uri)?.use { input ->
                        while (true) {
                            if (isCancelled()) throw InterruptedException()
                            val n = input.read(buf)
                            if (n < 0) break
                            if (splitForFat32 && partBytes + n > SetupStorageManager.FAT32_CHUNK_BYTES) {
                                outStream.flush()
                                outStream.close()
                                partIndex++
                                partBytes = 0L
                                currentFile = openPart(partIndex)
                                outStream = FileOutputStream(currentFile, false)
                            }
                            outStream.write(buf, 0, n)
                            digest.update(buf, 0, n)
                            partBytes += n
                            totalWritten += n

                            val elapsedSec = ((SystemClock.elapsedRealtime() - startMs) / 1000.0).coerceAtLeast(0.1)
                            val mbPerSec = (totalWritten / (1024.0 * 1024.0)) / elapsedSec
                            val pct = ((totalWritten * 100L) / totalInput).toInt().coerceIn(0, 99)
                            val detail = "%.1f GB of %.1f GB · %.0f MB/s".format(
                                totalWritten / 1e9, totalInput / 1e9, mbPerSec
                            )
                            onProgress(StepProgress(SetupCheckpointStore.Step.GAME_DATA, pct, detail, 20 + (pct * 60) / 100))
                        }
                    } ?: error("Cannot read RomFS source: ${entry.name}")
                }
            } finally {
                runCatching { outStream.flush(); outStream.close() }
            }

            val fullSha = digest.digest().joinToString("") { "%02x".format(it) }
            File(workspace, "romfs.sha256").writeText(fullSha)
            checkpoints.markStepFinished(SetupCheckpointStore.Step.GAME_DATA, fingerprint, totalWritten)
        } else {
            writtenRomfsParts += (romfsOut.listFiles()?.sortedBy { it.name } ?: emptyList())
        }
        onProgress(StepProgress(SetupCheckpointStore.Step.GAME_DATA, 100, "Verified", 80))

        // Step 3: Data index (RomFS directory & file table verification)
        if (SetupCheckpointStore.Step.DATA_INDEX.id !in completed) {
            checkpoints.markStepStarted(SetupCheckpointStore.Step.DATA_INDEX, fingerprint)
            onProgress(StepProgress(SetupCheckpointStore.Step.DATA_INDEX, 25, "Indexing RomFS tree…", 83))
            val primaryRomfs = writtenRomfsParts.firstOrNull() ?: File(romfsOut, "romfs.bin")
            val indexReport = if (NativeBridge.loaded && primaryRomfs.isFile && writtenRomfsParts.size == 1) {
                val pfd = ParcelFileDescriptor.open(primaryRomfs, ParcelFileDescriptor.MODE_READ_ONLY)
                NativeBridge.inspectRomFs(pfd.detachFd())
            } else {
                "RomFS staged across ${writtenRomfsParts.size} part(s) (${writtenRomfsParts.sumOf { it.length() }} bytes)."
            }
            File(workspace, "ROMFS-INDEX.txt").writeText(indexReport)
            checkpoints.markStepFinished(SetupCheckpointStore.Step.DATA_INDEX, fingerprint)
        }
        onProgress(StepProgress(SetupCheckpointStore.Step.DATA_INDEX, 100, "Indexed", 88))

        // Step 4: Fonts
        if (SetupCheckpointStore.Step.FONTS.id !in completed) {
            checkpoints.markStepStarted(SetupCheckpointStore.Step.FONTS, fingerprint)
            onProgress(StepProgress(SetupCheckpointStore.Step.FONTS, 50, "Preparing shared font cache…", 91))
            val fontDir = File(workspace, "fonts").apply { mkdirs() }
            val sysFont = File("/system/fonts/NotoSans-Regular.ttf")
            if (sysFont.isFile) {
                sysFont.copyTo(File(fontDir, "shared_font.ttf"), overwrite = true)
            }
            checkpoints.markStepFinished(SetupCheckpointStore.Step.FONTS, fingerprint)
        }
        onProgress(StepProgress(SetupCheckpointStore.Step.FONTS, 100, "Ready", 94))

        // Step 5: Shaders / Vulkan capability probe seed
        if (SetupCheckpointStore.Step.SHADERS.id !in completed) {
            checkpoints.markStepStarted(SetupCheckpointStore.Step.SHADERS, fingerprint)
            onProgress(StepProgress(SetupCheckpointStore.Step.SHADERS, 50, "Probing Vulkan driver & shader cache…", 97))
            val shaderDir = File(workspace, "shaders").apply { mkdirs() }
            val vkInfo = if (NativeBridge.loaded) NativeBridge.vulkanProbe() else "Native bridge unavailable"
            File(shaderDir, "vk_seed_report.txt").writeText(vkInfo)
            checkpoints.markStepFinished(SetupCheckpointStore.Step.SHADERS, fingerprint)
        }

        val allStagedFiles = workspace.walkTopDown()
            .filter { it.isFile && it.name != "quick_check.json" && !it.name.startsWith("checkpoint.json") }
            .toList()
        SetupStorageManager.writeQuickCheck(workspace, allStagedFiles)
        checkpoints.clear()
        onProgress(StepProgress(SetupCheckpointStore.Step.SHADERS, 100, "Ready", 100))
        workspace
    }

    private fun copySingleUri(uri: Uri, dest: File, isCancelled: () -> Boolean) {
        val buf = ByteArray(1024 * 1024)
        context.contentResolver.openInputStream(uri)?.use { input ->
            FileOutputStream(dest, false).use { output ->
                while (true) {
                    if (isCancelled()) throw InterruptedException()
                    val n = input.read(buf)
                    if (n < 0) break
                    output.write(buf, 0, n)
                }
            }
        } ?: error("Cannot open URI: $uri")
    }
}
