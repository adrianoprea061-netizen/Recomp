package dev.armrecomp.launcher.setup

import android.content.Context
import org.json.JSONObject
import java.io.File

enum class SetupStep(val index: Int, val title: String) {
    VALIDATE(0, "Verifying source files & keys"),
    EXTRACT_DECRYPT(1, "Extracting / merging 1.4.3 ExeFS & RomFS"),
    DECOMPRESS_NSO(2, "Decompressing NSO0 segments"),
    LIFT_CPP(3, "Lifting AArch64 instructions to C++"),
    BUILD_NATIVE(4, "Compiling recompiled game module"),
    FINALIZE(5, "Finalizing installation")
}

data class SetupCheckpoint(
    val routeType: String, // "DUMP" or "PACKAGE"
    val uris: Map<String, String>,
    val completedStepIndex: Int,
    val currentStep: SetupStep,
    val stepProgressPercent: Int,
    val statusDetail: String,
    val isPausedOrCancelled: Boolean
)

class SetupCheckpointStore(context: Context) {
    private val file = File(context.filesDir, "setup_checkpoint.json")

    @Synchronized
    fun save(cp: SetupCheckpoint) {
        val json = JSONObject().apply {
            put("routeType", cp.routeType)
            put("completedStepIndex", cp.completedStepIndex)
            put("currentStep", cp.currentStep.name)
            put("stepProgressPercent", cp.stepProgressPercent)
            put("statusDetail", cp.statusDetail)
            put("isPausedOrCancelled", cp.isPausedOrCancelled)
            put("uris", JSONObject(cp.uris))
        }
        val tmp = File(file.parentFile, "setup_checkpoint.json.tmp")
        tmp.writeText(json.toString(2))
        tmp.renameTo(file)
    }

    @Synchronized
    fun load(): SetupCheckpoint? {
        if (!file.exists()) return null
        return try {
            val json = JSONObject(file.readText())
            val urisObj = json.getJSONObject("uris")
            val uris = buildMap {
                urisObj.keys().forEach { k -> put(k, urisObj.getString(k)) }
            }
            SetupCheckpoint(
                routeType = json.getString("routeType"),
                uris = uris,
                completedStepIndex = json.getInt("completedStepIndex"),
                currentStep = SetupStep.valueOf(json.getString("currentStep")),
                stepProgressPercent = json.getInt("stepProgressPercent"),
                statusDetail = json.getString("statusDetail"),
                isPausedOrCancelled = json.getBoolean("isPausedOrCancelled")
            )
        } catch (_: Exception) {
            null
        }
    }

    @Synchronized
    fun markCancelled() {
        load()?.let { save(it.copy(isPausedOrCancelled = true, statusDetail = "Cancelled — tap Resume to continue.")) }
    }

    @Synchronized
    fun clear() {
        file.delete()
    }
}
