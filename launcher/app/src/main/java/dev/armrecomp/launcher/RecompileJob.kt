package dev.armrecomp.launcher

/**
 * Describes the safe hand-off point for an on-device static-recompilation engine.
 * This is a job model only: the actual game-specific engine must be separately integrated.
 */
object RecompileJob {
    fun describe(assetFolderUri: String): String = buildString {
        appendLine("Recompilation job prepared")
        appendLine("Input: selected local assets folder")
        appendLine("Execution target: arm64-v8a")
        appendLine("Mode: on-device native engine integration")
        appendLine("Input requirement: authorized, already-decrypted assets or homebrew project data")
        appendLine("Next integration steps:")
        appendLine("1. Connect the licensed game-specific recompilation source.")
        appendLine("2. Map its required asset layout to this selected folder.")
        appendLine("3. Build the native engine for arm64-v8a.")
        appendLine("4. Invoke the engine through JNI and stream progress/log output.")
        appendLine("")
        appendLine("Engine status: NOT INTEGRATED — no recompilation has started.")
        appendLine("Selected folder reference: $assetFolderUri")
    }
}
