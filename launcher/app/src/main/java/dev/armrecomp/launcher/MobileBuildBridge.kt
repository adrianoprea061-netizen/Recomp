package dev.armrecomp.launcher

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.StatFs
import android.provider.DocumentsContract
import java.io.File

/**
 * Exports the generated C++ project to user-visible shared storage and asks
 * Termux to compile it locally on the Android device. No remote build server
 * or PC/NDK is involved. Termux + clang are an optional external dependency.
 */
object MobileBuildBridge {
    data class Result(val message: String, val exportedPath: String)

    fun exportAndLaunch(activity: Activity, selectedTree: Uri, generatedProject: File): Result {
        require(generatedProject.isDirectory) { "Generated C++ project directory is missing." }
        val src = File(generatedProject, "src")
        require(File(generatedProject, "image.bin").isFile &&
            File(src, "table.cpp").isFile && File(src, "functions.h").isFile &&
            (src.listFiles()?.any { it.name.startsWith("part_") && it.extension == "cpp" } == true)) {
            "The generated project is incomplete. Run the NSO-to-C++ lifter first."
        }

        val treeId = DocumentsContract.getTreeDocumentId(selectedTree)
        require(treeId.startsWith("primary:")) {
            "Choose a folder on the phone's internal shared storage (for example Downloads). Termux cannot reliably access this provider."
        }
        val relative = Uri.decode(treeId.substringAfter("primary:")).trim('/')
        require(relative.isNotBlank()) { "Choose a folder inside shared storage, such as Download." }
        val publicBase = File("/storage/emulated/0", relative)
        val available = try { StatFs(publicBase.absolutePath).availableBytes } catch (_: Exception) { Long.MAX_VALUE }
        val required = directoryBytes(generatedProject) + 96L * 1024L * 1024L
        require(available >= required) {
            "Not enough free shared storage. Need approximately ${required / (1024 * 1024)} MiB."
        }

        val resolver = activity.contentResolver
        val rootDoc = DocumentsContract.buildDocumentUriUsingTree(
            selectedTree, DocumentsContract.getTreeDocumentId(selectedTree)
        )
        val folderName = "ARMRecompBuild-${System.currentTimeMillis()}"
        val buildFolderUri = DocumentsContract.createDocument(
            resolver, rootDoc, DocumentsContract.Document.MIME_TYPE_DIR, folderName
        ) ?: error("Could not create the build folder in the selected location.")
        val buildPath = File(publicBase, folderName).absolutePath

        val srcUri = createDir(resolver, buildFolderUri, "src")
        val runtimeUri = createDir(resolver, buildFolderUri, "runtime")
        copyTree(resolver, src, srcUri)
        copyFile(resolver, File(generatedProject, "image.bin"), buildFolderUri)
        listOf("LIFT-REPORT.txt", "imports.txt").forEach { name ->
            File(generatedProject, name).takeIf { it.isFile }?.let { copyFile(resolver, it, buildFolderUri) }
        }

        val runtimeFiles = listOf("botw_rt.h", "rt_simd.h", "rt.cpp", "rt_kernel.inc", "rt_romfs.inc")
        for (name in runtimeFiles) {
            val temp = File.createTempFile("armrecomp-$name", ".tmp", activity.cacheDir)
            try {
                activity.assets.open("mobile-build/$name").use { input ->
                    temp.outputStream().use { output -> input.copyTo(output) }
                }
                copyFile(resolver, temp, runtimeUri, name)
            } finally { temp.delete() }
        }
        // The stable module entry point is shipped as app asset so the installed APK
        // does not depend on a source checkout being present on the phone.
        val moduleEntry = activity.assets.open("mobile-build/module_entry.cpp").use { input ->
            File.createTempFile("armrecomp-module-entry", ".cpp", activity.cacheDir).also { temp ->
                temp.outputStream().use { output -> input.copyTo(output) }
            }
        }
        try { copyFile(resolver, moduleEntry, buildFolderUri) } finally { moduleEntry.delete() }
        val script = activity.assets.open("mobile-build/build_mobile.sh").bufferedReader().use { it.readText() }
        createTextFile(resolver, buildFolderUri, "build_mobile.sh", script)
        createTextFile(resolver, buildFolderUri, "MOBILE-BUILD-README.txt", readme(buildPath))

        val termuxMessage = launchTermux(activity, buildPath)
        return Result(
            "Mobile build package exported to:\n$buildPath\n\n$termuxMessage\n\nAfter a successful build, import build/libarmrecomp_game.so from the launcher's main screen. Keep image.bin in the app workspace. This module is not a playable BOTW port.",
            buildPath
        )
    }

    private fun launchTermux(activity: Activity, buildPath: String): String {
        try {
            activity.packageManager.getPackageInfo("com.termux", 0)
        } catch (_: Exception) {
            return "Termux was not detected. Install Termux, open it, run: pkg update && pkg install clang binutils. Then run: termux-setup-storage. Finally execute: bash '$buildPath/build_mobile.sh'"
        }
        val quoted = "'" + buildPath.replace("'", "'\\''") + "'"
        val command = "cd $quoted && bash ./build_mobile.sh"
        val intent = Intent("com.termux.RUN_COMMAND").apply {
            setClassName("com.termux", "com.termux.app.RunCommandService")
            putExtra("com.termux.RUN_COMMAND_PATH", "/data/data/com.termux/files/usr/bin/bash")
            putExtra("com.termux.RUN_COMMAND_ARGUMENTS", arrayOf("-lc", command))
            putExtra("com.termux.RUN_COMMAND_WORKDIR", buildPath)
            putExtra("com.termux.RUN_COMMAND_BACKGROUND", false)
        }
        return try {
            activity.startService(intent)
            "Sent the compile job to Termux. If Termux rejects it, enable 'Allow external apps to run commands' in Termux settings, grant ARM Recomp Launcher the RUN_COMMAND permission, then run the manual command shown in MOBILE-BUILD-README.txt."
        } catch (e: SecurityException) {
            "The build package is exported, but Termux blocked external commands. Enable 'Allow external apps to run commands' in Termux settings and grant ARM Recomp Launcher the RUN_COMMAND permission. Then run: bash '$buildPath/build_mobile.sh'"
        } catch (e: Exception) {
            "The build package is exported, but automatic Termux launch failed (${e.message ?: e.javaClass.simpleName}). Open Termux and run: bash '$buildPath/build_mobile.sh'"
        }
    }

    private fun directoryBytes(dir: File): Long = dir.walkTopDown().filter { it.isFile }.sumOf { it.length() }

    private fun createDir(resolver: android.content.ContentResolver, parent: Uri, name: String): Uri =
        DocumentsContract.createDocument(resolver, parent, DocumentsContract.Document.MIME_TYPE_DIR, name)
            ?: error("Could not create export directory '$name'.")

    private fun copyTree(resolver: android.content.ContentResolver, source: File, target: Uri) {
        source.listFiles()?.sortedBy { it.name }?.forEach { child ->
            if (child.isDirectory) copyTree(resolver, child, createDir(resolver, target, child.name))
            else copyFile(resolver, child, target)
        }
    }

    private fun copyFile(resolver: android.content.ContentResolver, source: File, parent: Uri, outputName: String = source.name) {
        val mime = when (outputName.substringAfterLast('.', "").lowercase()) {
            "cpp", "h" -> "text/plain"
            "bin", "so" -> "application/octet-stream"
            else -> "text/plain"
        }
        val target = DocumentsContract.createDocument(resolver, parent, mime, outputName)
            ?: error("Could not create $outputName in export folder.")
        source.inputStream().buffered().use { input ->
            resolver.openOutputStream(target, "w")?.buffered()?.use { output -> input.copyTo(output) }
                ?: error("Could not write ${source.name} to shared storage.")
        }
    }

    private fun createTextFile(resolver: android.content.ContentResolver, parent: Uri, name: String, text: String) {
        val target = DocumentsContract.createDocument(resolver, parent, "text/plain", name)
            ?: error("Could not create $name.")
        resolver.openOutputStream(target, "w")?.bufferedWriter()?.use { it.write(text) }
            ?: error("Could not write $name.")
    }

    private fun readme(path: String) = """ARM Recomp Launcher - on-device build

This package was exported from the Android launcher. It compiles the generated C++ on this Android device using Termux clang.

Requirements:
1. Install Termux from F-Droid or the official Termux GitHub releases.
2. In Termux run: pkg update && pkg install clang binutils
3. Run: termux-setup-storage and grant the storage permission.
4. If automatic launch was blocked, enable 'Allow external apps to run commands' in Termux settings and grant ARM Recomp Launcher the RUN_COMMAND permission.
5. Run: bash '$path/build_mobile.sh'

Output: build/libarmrecomp_game.so

Import that .so using ARM Recomp Launcher's 'Import and load compiled ARM64 module' button.
The generated module uses the launcher's runtime ABI and may still fail to load if the runtime ABI or dependencies differ.

This compiles generated code together with the current experimental runtime on the phone. It still does not implement all Horizon services, GPU rendering, audio, input, or full BOTW startup. A successful compile does not mean the game is playable.
"""
}
