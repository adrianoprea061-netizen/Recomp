package dev.armrecomp.launcher.setup

import android.content.Context
import android.content.Intent
import androidx.work.*

class SetupManager(private val context: Context) {

    private val workManager = WorkManager.getInstance(context)
    private val store = SetupCheckpointStore(context)

    fun validateAndStart(route: SetupRoute): ValidationResult {
        val check = SetupValidator.validateBeforeWrite(context, route)
        if (check is ValidationResult.Rejected) {
            return check
        }

        val valid = check as ValidationResult.Valid
        takePersistableUriPermissions(route, valid)

        val checkpoint = when (route) {
            is SetupRoute.RomFsExeFsDump -> SetupCheckpoint(
                routeType = "DUMP",
                uris = buildMap {
                    put("exefsFolderUri", route.exefsFolderUri.toString())
                    valid.resolvedExefsMap.forEach { (name, uri) ->
                        put("exefs:$name", uri.toString())
                    }
                    valid.resolvedRomfsParts.forEachIndexed { idx, uri ->
                        put("romfs_part:%04d".format(idx), uri.toString())
                    }
                },
                completedStepIndex = -1,
                currentStep = SetupStep.VALIDATE,
                stepProgressPercent = 0,
                statusDetail = "Starting 1.4.3 RomFS + ExeFS dump setup...",
                isPausedOrCancelled = false
            )
            is SetupRoute.XciNspWithUpdateAndKeys -> SetupCheckpoint(
                routeType = "PACKAGE",
                uris = mapOf(
                    "baseGameUri" to route.baseGameUri.toString(),
                    "updateNspUri" to route.updateNspUri.toString(),
                    "prodKeysUri" to route.prodKeysUri.toString()
                ),
                completedStepIndex = -1,
                currentStep = SetupStep.VALIDATE,
                stepProgressPercent = 0,
                statusDetail = "Starting 1.0.0 + 1.4.3 decrypt & merge setup...",
                isPausedOrCancelled = false
            )
        }

        store.save(checkpoint)
        enqueueWorker(ExistingWorkPolicy.REPLACE)
        return valid
    }

    fun cancelSetup() {
        store.markCancelled()
        workManager.cancelUniqueWork(SetupWorker.UNIQUE_WORK_NAME)
    }

    fun canResume(): Boolean = store.load()?.isPausedOrCancelled == true

    fun resumeSetup(): Boolean {
        val cp = store.load() ?: return false
        store.save(cp.copy(isPausedOrCancelled = false, statusDetail = "Resuming from ${cp.currentStep.title}..."))
        enqueueWorker(ExistingWorkPolicy.REPLACE)
        return true
    }

    fun observeWorkInfo() = workManager.getWorkInfosForUniqueWorkLiveData(SetupWorker.UNIQUE_WORK_NAME)

    private fun enqueueWorker(policy: ExistingWorkPolicy) {
        val request = OneTimeWorkRequestBuilder<SetupWorker>()
            .setExpedited(OutOfQuotaPolicy.RUN_AS_NON_EXPEDITED_WORK_REQUEST)
            .build()
        workManager.enqueueUniqueWork(SetupWorker.UNIQUE_WORK_NAME, policy, request)
    }

    private fun takePersistableUriPermissions(route: SetupRoute, valid: ValidationResult.Valid) {
        val uris = when (route) {
            is SetupRoute.RomFsExeFsDump -> listOf(route.exefsFolderUri) + valid.resolvedRomfsParts
            is SetupRoute.XciNspWithUpdateAndKeys -> listOf(route.baseGameUri, route.updateNspUri, route.prodKeysUri)
        }
        uris.forEach { uri ->
            try {
                context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (_: SecurityException) {
            }
        }
    }
}
