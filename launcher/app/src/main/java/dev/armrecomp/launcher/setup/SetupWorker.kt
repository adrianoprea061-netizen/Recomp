package dev.armrecomp.launcher.setup

import android.content.Context
import androidx.work.CoroutineWorker
import androidx.work.WorkerParameters
import androidx.work.workDataOf

/**
 * The v0.14.0 release supports staging and static NSO analysis via DeviceBuildJob.
 * The decrypt, NSO-unpack, lifting, and native-compile JNI APIs referenced by the
 * experimental setup flow do not exist, so this worker is deliberately disabled
 * rather than pretending those stages are implemented.
 */
class SetupWorker(
    appContext: Context,
    params: WorkerParameters
) : CoroutineWorker(appContext, params) {

    override suspend fun doWork(): Result = Result.failure(
        workDataOf("error" to "The experimental setup pipeline is unavailable in v0.14.0. Use the supported device-build workspace.")
    )

    companion object {
        const val UNIQUE_WORK_NAME = "botw_on_device_setup"
    }
}
