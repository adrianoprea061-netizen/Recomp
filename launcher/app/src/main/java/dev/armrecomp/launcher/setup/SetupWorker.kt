package dev.armrecomp.launcher.setup

import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.work.*
import dev.armrecomp.launcher.NativeBridge
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.ensureActive
import java.io.File
import java.io.FileOutputStream
import kotlin.coroutines.coroutineContext

class SetupWorker(
    appContext: Context,
    params: WorkerParameters
) : CoroutineWorker(appContext, params) {

    private val store = SetupCheckpointStore(appContext)
    private val notificationManager =
        appContext.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager

    override suspend fun doWork(): Result {
        val cp = store.load() ?: return Result.failure()
        ensureNotificationChannel()

        val powerManager = applicationContext.getSystemService(Context.POWER_SERVICE) as PowerManager
        val wakeLock = powerManager.newWakeLock(
            PowerManager.PARTIAL_WAKE_LOCK,
            "BotwRecomp::DeviceSetupWakeLock"
        )
        wakeLock.acquire(4 * 60 * 60 * 1000L)

        try {
            setForeground(createForegroundInfo(cp.currentStep, cp.stepProgressPercent, cp.statusDetail))

            val stagingDir = File(applicationContext.filesDir, "setup_staging").apply { mkdirs() }
            val finalDir = File(applicationContext.filesDir, "game_installed")

            // Step 0: Verify source files & keys before writing
            if (cp.completedStepIndex < SetupStep.VALIDATE.index) {
                reportProgress(cp, SetupStep.VALIDATE, 10, "Checking source files and headers...")
                val route = reconstructRoute(cp)
                when (val res = SetupValidator.validateBeforeWrite(applicationContext, route)) {
                    is ValidationResult.Rejected -> {
                        return Result.failure(workDataOf("error" to "${res.field}: ${res.reason}"))
                    }
                    is ValidationResult.Valid -> {
                        saveStepComplete(cp, SetupStep.VALIDATE, res.summary)
                    }
                }
            }

            // Step 1: Extract / Merge 1.4.3 ExeFS & RomFS
            if (cp.completedStepIndex < SetupStep.EXTRACT_DECRYPT.index) {
                executeExtractOrMerge(cp, stagingDir)
            }

            // Step 2: Decompress NSO0 segments (main, sdk, subsdk0)
            if (cp.completedStepIndex < SetupStep.DECOMPRESS_NSO.index) {
                reportProgress(cp, SetupStep.DECOMPRESS_NSO, 0, "Decompressing NSO0 modules (main, sdk, subsdk0)...")
                checkCancelled()
                val exefsDir = File(stagingDir, "exefs")
                val workDir = File(stagingDir, "work").apply { mkdirs() }

                for (mod in listOf("main", "sdk", "subsdk0")) {
                    val inNso = File(exefsDir, mod)
                    if (!inNso.exists()) continue
                    val outUnpacked = File(workDir, "$mod.unpacked")
                    val ok = NativeBridge.unpackNsoWithProgress(inNso.absolutePath, outUnpacked.absolutePath) { pct, msg ->
                        if (isStopped) return@unpackNsoWithProgress false
                        updateProgressSync(cp, SetupStep.DECOMPRESS_NSO, pct, "[$mod] $msg")
                        true
                    }
                    if (!ok) {
                        if (isStopped) throw CancellationException("Cancelled during NSO unpack")
                        return Result.failure(workDataOf("error" to "Failed to decompress NSO0 module: $mod"))
                    }
                }
                saveStepComplete(cp, SetupStep.DECOMPRESS_NSO, "NSO0 segments decompressed.")
            }

            // Step 3: Lift AArch64 instructions to C++
            if (cp.completedStepIndex < SetupStep.LIFT_CPP.index) {
                reportProgress(cp, SetupStep.LIFT_CPP, 0, "Lifting AArch64 code to C++...")
                checkCancelled()
                val unpackedMain = File(stagingDir, "work/main.unpacked").absolutePath
                val cppOutDir = File(stagingDir, "work/lifted_cpp").apply { mkdirs() }.absolutePath
                val ok = NativeBridge.liftExecutableToCpp(unpackedMain, cppOutDir) { pct, msg ->
                    if (isStopped) return@liftExecutableToCpp false
                    updateProgressSync(cp, SetupStep.LIFT_CPP, pct, msg)
                    true
                }
                if (!ok) {
                    if (isStopped) throw CancellationException("Cancelled during C++ lifting")
                    return Result.failure(workDataOf("error" to "Instruction lifter failed."))
                }
                saveStepComplete(cp, SetupStep.LIFT_CPP, "C++ translation complete.")
            }

            // Step 4: Compile native recompiled library
            if (cp.completedStepIndex < SetupStep.BUILD_NATIVE.index) {
                reportProgress(cp, SetupStep.BUILD_NATIVE, 0, "Compiling native ARM64 game library...")
                checkCancelled()
                val cppOutDir = File(stagingDir, "work/lifted_cpp").absolutePath
                val soOutPath = File(stagingDir, "libbotw_game.so").absolutePath
                val ok = NativeBridge.compileLiftedCpp(cppOutDir, soOutPath) { pct, msg ->
                    if (isStopped) return@compileLiftedCpp false
                    updateProgressSync(cp, SetupStep.BUILD_NATIVE, pct, msg)
                    true
                }
                if (!ok) {
                    if (isStopped) throw CancellationException("Cancelled during native build")
                    return Result.failure(workDataOf("error" to "Native compilation failed."))
                }
                saveStepComplete(cp, SetupStep.BUILD_NATIVE, "Compiled libbotw_game.so.")
            }

            // Step 5: Finalize
            reportProgress(cp, SetupStep.FINALIZE, 90, "Moving verified files into final directory...")
            if (finalDir.exists()) finalDir.deleteRecursively()
            if (!stagingDir.renameTo(finalDir)) {
                stagingDir.copyRecursively(finalDir, overwrite = true)
                stagingDir.deleteRecursively()
            }
            store.clear()
            return Result.success()

        } catch (ce: CancellationException) {
            store.markCancelled()
            return Result.failure(workDataOf("cancelled" to true))
        } finally {
            if (wakeLock.isHeld) wakeLock.release()
        }
    }

    private suspend fun executeExtractOrMerge(cp: SetupCheckpoint, stagingDir: File) {
        val exefsDir = File(stagingDir, "exefs").apply { mkdirs() }
        val romfsDir = File(stagingDir, "romfs").apply { mkdirs() }

        if (cp.routeType == "DUMP") {
            val exefsEntries = cp.uris.filterKeys { it.startsWith("exefs:") }
            var idx = 0
            for ((key, uriStr) in exefsEntries) {
                val binName = key.removePrefix("exefs:")
                reportProgress(cp, SetupStep.EXTRACT_DECRYPT, 5 + idx * 4, "Copying ExeFS/$binName...")
                concatenateUrisWithResume(listOf(Uri.parse(uriStr)), File(exefsDir, binName), cp, 5, 25)
                idx++
            }

            val partUris = cp.uris
                .filterKeys { it.startsWith("romfs_part:") }
                .toSortedMap()
                .values
                .map(Uri::parse)

            reportProgress(cp, SetupStep.EXTRACT_DECRYPT, 25, "Assembling 1.4.3 RomFS (${partUris.size} file(s))...")
            concatenateUrisWithResume(partUris, File(romfsDir, "romfs.bin"), cp, 25, 100)
        } else {
            reportProgress(cp, SetupStep.EXTRACT_DECRYPT, 5, "Decrypting & merging 1.0.0 Base + 1.4.3 Update...")
            val ok = NativeBridge.decryptAndMergePackage(
                context = applicationContext,
                baseGameUri = cp.uris["baseGameUri"]!!,
                updateNspUri = cp.uris["updateNspUri"]!!,
                prodKeysUri = cp.uris["prodKeysUri"]!!,
                outExefsDir = exefsDir.absolutePath,
                outRomfsPath = File(romfsDir, "romfs.bin").absolutePath
            ) { pct: Int, msg: String ->
                if (isStopped) return@decryptAndMergePackage false
                updateProgressSync(cp, SetupStep.EXTRACT_DECRYPT, pct, msg)
                true
            }
            if (!ok) {
                if (isStopped) throw CancellationException("Cancelled during NCA decryption/merge")
                throw IllegalStateException("Failed to decrypt and merge 1.0.0 + 1.4.3 packages with prod.keys.")
            }
        }

        saveStepComplete(cp, SetupStep.EXTRACT_DECRYPT, "1.4.3 ExeFS (main, sdk, subsdk0) & RomFS ready.")
    }

    private suspend fun concatenateUrisWithResume(
        parts: List<Uri>,
        dest: File,
        cp: SetupCheckpoint,
        startPct: Int,
        endPct: Int
    ) {
        if (dest.exists() && !File(dest.parentFile, "${dest.name}.part").exists()) return
        val partFile = File(dest.parentFile, "${dest.name}.part")
        var alreadyWritten = if (partFile.exists()) partFile.length() else 0L

        FileOutputStream(partFile, alreadyWritten > 0).use { out ->
            val buf = ByteArray(1024 * 1024)
            var streamCursor = 0L

            for ((partIdx, uri) in parts.withIndex()) {
                val partLen = applicationContext.contentResolver.openFileDescriptor(uri, "r")?.use { it.statSize } ?: -1L
                if (partLen > 0 && streamCursor + partLen <= alreadyWritten) {
                    streamCursor += partLen
                    continue
                }

                applicationContext.contentResolver.openInputStream(uri)?.use { input ->
                    val skipInThisPart = (alreadyWritten - streamCursor).coerceAtLeast(0L)
                    var skipped = 0L
                    while (skipped < skipInThisPart) {
                        val s = input.skip(skipInThisPart - skipped)
                        if (s <= 0) break
                        skipped += s
                    }
                    streamCursor += skipped

                    while (true) {
                        coroutineContext.ensureActive()
                        if (isStopped) throw CancellationException("User cancelled copy")
                        val n = input.read(buf)
                        if (n <= 0) break
                        out.write(buf, 0, n)
                        streamCursor += n
                        alreadyWritten = streamCursor

                        if (streamCursor % (32L * 1024 * 1024) == 0L) {
                            val gb = streamCursor / (1024.0 * 1024.0 * 1024.0)
                            val pct = startPct + ((partIdx + 1) * (endPct - startPct)) / parts.size
                            reportProgress(
                                cp,
                                SetupStep.EXTRACT_DECRYPT,
                                pct.coerceAtMost(endPct - 1),
                                "RomFS: %.2f GB written (part ${partIdx + 1}/${parts.size})...".format(gb)
                            )
                        }
                    }
                }
            }
        }
        partFile.renameTo(dest)
    }

    private suspend fun checkCancelled() {
        coroutineContext.ensureActive()
        if (isStopped) throw CancellationException("Setup cancelled")
    }

    private fun saveStepComplete(cp: SetupCheckpoint, step: SetupStep, detail: String) {
        store.save(
            cp.copy(
                completedStepIndex = step.index,
                currentStep = step,
                stepProgressPercent = 100,
                statusDetail = detail,
                isPausedOrCancelled = false
            )
        )
    }

    private suspend fun reportProgress(cp: SetupCheckpoint, step: SetupStep, pct: Int, detail: String) {
        updateProgressSync(cp, step, pct, detail)
        setForeground(createForegroundInfo(step, pct, detail))
        setProgress(workDataOf("step" to step.name, "pct" to pct, "detail" to detail))
    }

    private fun updateProgressSync(cp: SetupCheckpoint, step: SetupStep, pct: Int, detail: String) {
        store.save(
            cp.copy(
                currentStep = step,
                stepProgressPercent = pct,
                statusDetail = detail,
                isPausedOrCancelled = false
            )
        )
        notificationManager.notify(NOTIF_ID, buildNotification(step, pct, detail))
    }

    private fun createForegroundInfo(step: SetupStep, pct: Int, detail: String): ForegroundInfo {
        val notif = buildNotification(step, pct, detail)
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ForegroundInfo(NOTIF_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC)
        } else {
            ForegroundInfo(NOTIF_ID, notif)
        }
    }

    private fun buildNotification(step: SetupStep, pct: Int, detail: String) =
        NotificationCompat.Builder(applicationContext, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.stat_sys_download)
            .setContentTitle("Setup (${step.index + 1}/${SetupStep.entries.size}): ${step.title}")
            .setContentText(detail)
            .setProgress(100, pct.coerceIn(0, 100), pct == 0)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .addAction(
                android.R.drawable.ic_menu_close_clear_cancel,
                "Cancel",
                WorkManager.getInstance(applicationContext).createCancelPendingIntent(id)
            )
            .build()

    private fun ensureNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "On-Device Game Setup",
                NotificationManager.IMPORTANCE_LOW
            )
            notificationManager.createNotificationChannel(ch)
        }
    }

    private fun reconstructRoute(cp: SetupCheckpoint): SetupRoute {
        return if (cp.routeType == "DUMP") {
            val partUris = cp.uris.filterKeys { it.startsWith("romfs_part:") }
                .toSortedMap()
                .values
                .map(Uri::parse)
            val romfsSrc = if (partUris.size == 1) {
                RomFsSource.SingleImage(partUris.first())
            } else {
                RomFsSource.SplitParts(partUris)
            }
            SetupRoute.RomFsExeFsDump(
                exefsFolderUri = Uri.parse(cp.uris["exefsFolderUri"]!!),
                romfsSource = romfsSrc
            )
        } else {
            SetupRoute.XciNspWithUpdateAndKeys(
                baseGameUri = Uri.parse(cp.uris["baseGameUri"]!!),
                updateNspUri = Uri.parse(cp.uris["updateNspUri"]!!),
                prodKeysUri = Uri.parse(cp.uris["prodKeysUri"]!!)
            )
        }
    }

    companion object {
        const val UNIQUE_WORK_NAME = "botw_on_device_setup"
        private const val CHANNEL_ID = "setup_progress_channel"
        private const val NOTIF_ID = 4102
    }
}
