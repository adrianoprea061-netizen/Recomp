package dev.armrecomp.launcher.setup

import java.io.File
import org.json.JSONArray
import org.json.JSONObject

class SetupCheckpointStore(private val workspaceDir: File) {
    enum class Step(val id: String, val title: String) {
        GAME_CODE("game_code", "Game code"),
        GAME_DATA("game_data", "Game data"),
        DATA_INDEX("data_index", "Data index"),
        FONTS("fonts", "Fonts"),
        SHADERS("shaders", "Shaders")
    }

    data class State(
        val completedSteps: Set<String>,
        val inProgressStep: String?,
        val inputFingerprint: String,
        val romfsBytesWritten: Long
    )

    private val file = File(workspaceDir, "checkpoint.json")

    fun load(): State {
        if (!file.isFile) return State(emptySet(), null, "", 0L)
        return try {
            val obj = JSONObject(file.readText())
            val arr = obj.optJSONArray("completedSteps") ?: JSONArray()
            val set = buildSet {
                for (i in 0 until arr.length()) add(arr.getString(i))
            }
            State(
                completedSteps = set,
                inProgressStep = obj.optString("inProgressStep").takeIf { it.isNotEmpty() },
                inputFingerprint = obj.optString("inputFingerprint", ""),
                romfsBytesWritten = obj.optLong("romfsBytesWritten", 0L)
            )
        } catch (_: Exception) {
            State(emptySet(), null, "", 0L)
        }
    }

    fun wasInterrupted(): Boolean {
        val st = load()
        return st.inProgressStep != null || st.completedSteps.isNotEmpty()
    }

    fun markStepStarted(step: Step, fingerprint: String) {
        val current = load()
        val base = if (current.inputFingerprint == fingerprint) current.completedSteps else emptySet()
        save(State(base, step.id, fingerprint, 0L))
    }

    fun markStepFinished(step: Step, fingerprint: String, romfsBytes: Long = 0L) {
        val current = load()
        val base = if (current.inputFingerprint == fingerprint) current.completedSteps else emptySet()
        save(State(base + step.id, null, fingerprint, maxOf(current.romfsBytesWritten, romfsBytes)))
    }

    fun clear() {
        if (file.exists()) file.delete()
    }

    private fun save(state: State) {
        workspaceDir.mkdirs()
        val obj = JSONObject()
        obj.put("completedSteps", JSONArray(state.completedSteps.toList()))
        obj.put("inProgressStep", state.inProgressStep ?: "")
        obj.put("inputFingerprint", state.inputFingerprint)
        obj.put("romfsBytesWritten", state.romfsBytesWritten)
        val tmp = File(workspaceDir, "checkpoint.json.tmp")
        tmp.writeText(obj.toString(2))
        tmp.renameTo(file)
    }
}
