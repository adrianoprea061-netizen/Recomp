package dev.armrecomp.launcher

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import java.io.File
import java.io.FileOutputStream

/**
 * Stages a user-supplied, already-decrypted dump into app-private storage.
 * It deliberately does not open NSP/NCA payloads, use keys, or decrypt content.
 * This is a reproducible build-workspace preparation step, not a claim that a
 * complete BOTW native compiler/runtime is present on Android.
 */
object DeviceBuildJob {
    private data class Item(val relative: String, val uri: Uri, val size: Long)
    private const val MAX_FILES = 200_000
    private const val MAX_DEPTH = 24

    fun prepare(context: Context, tree: Uri): String {
        val cr = context.contentResolver
        val rootId = DocumentsContract.getTreeDocumentId(tree)
        val root = DocumentsContract.buildDocumentUriUsingTree(tree, rootId)
        val found = mutableListOf<Item>()
        scan(context, tree, root, "", 0, found)
        if (found.isEmpty()) return "No readable files found in the selected folder."

        val main = found.firstOrNull { it.relative.substringAfterLast('/').equals("main", true) }
        val romfs = found.firstOrNull { it.relative.substringAfterLast('/').equals("romfs.bin", true) }
        val exefsNames = found.map { it.relative.substringAfterLast('/').lowercase() }.toSet()
        val cpp = found.filter { it.relative.endsWith(".cpp", true) }

        val workspace = File(context.filesDir, "device-build-workspace")
        if (workspace.exists()) workspace.deleteRecursively()
        val input = File(workspace, "input").apply { mkdirs() }
        var copied = 0L
        val copyCandidates = found.filter { item ->
            val n = item.relative.substringAfterLast('/').lowercase()
            n == "main" || n == "sdk" || n == "subsdk0" || n == "romfs.bin" ||
                n.endsWith(".npdm") || n.endsWith(".cpp") || n.endsWith(".h") ||
                n.endsWith(".hpp") || n.endsWith(".bin")
        }
        for (item in copyCandidates) {
            val dest = File(input, item.relative).canonicalFile
            if (!dest.path.startsWith(input.canonicalPath + File.separator)) continue
            dest.parentFile?.mkdirs()
            cr.openInputStream(item.uri)?.use { src -> FileOutputStream(dest).use { out -> src.copyTo(out) } }
            copied += dest.length()
        }

        val mainFile = main?.let { File(input, it.relative) }
        val mainMagic = mainFile?.takeIf { it.isFile }?.inputStream()?.use { s ->
            val header = ByteArray(4)
            if (s.read(header) == 4) header else byteArrayOf()
        }
        val validNso = mainMagic?.contentEquals("NSO0".toByteArray(Charsets.US_ASCII)) == true
        val hasRomfs = romfs != null
        val hasSdk = "sdk" in exefsNames
        val hasSubsdk = "subsdk0" in exefsNames
        val analysisFile = File(workspace, "NSO-ANALYSIS.txt")
        val analysisReport = if (validNso && mainFile != null && NativeBridge.loaded) {
            NativeBridge.analyzeNso(mainFile.absolutePath).also { analysisFile.writeText(it) }
        } else if (validNso) {
            "Native analysis unavailable: arm64 native library is not loaded."
        } else {
            "Skipped: no valid NSO0 main executable was staged."
        }

        val manifest = buildString {
            appendLine("ARM Recomp Launcher device build workspace v0.14.0")
            appendLine("Input mode: user-provided, already-decrypted files")
            appendLine("Created: ${System.currentTimeMillis()}")
            appendLine("Files scanned: ${found.size}")
            appendLine("Files staged: ${copyCandidates.size}")
            appendLine("Bytes staged: $copied")
            appendLine("main present: ${main != null}")
            appendLine("main NSO0 header valid: $validNso")
            appendLine("sdk present: $hasSdk")
            appendLine("subsdk0 present: $hasSubsdk")
            appendLine("romfs.bin present: $hasRomfs")
            appendLine("generated C++ sources: ${cpp.size}")
            appendLine("NSO analysis report: ${analysisFile.exists()}")
            appendLine("")
            appendLine("No NSP/NCA decryption or key handling was performed.")
            appendLine("NSO analysis is static metadata/opcode-family inspection only; it does not emit game C++.")
            appendLine("This workspace is staged input, not a compiled game.")
        }
        File(workspace, "BUILD-MANIFEST.txt").writeText(manifest)
        File(workspace, "build-status.txt").writeText(
            if (validNso && hasRomfs && hasSdk && hasSubsdk) "INPUTS_LOOK_COMPLETE" else "INPUTS_INCOMPLETE"
        )

        return buildString {
            appendLine("ON-DEVICE BUILD WORKSPACE PREPARED")
            appendLine("Location: ${workspace.absolutePath}")
            appendLine("Scanned ${found.size} files; staged ${copyCandidates.size} files (${copied / (1024 * 1024)} MiB).")
            appendLine("")
            appendLine("Dump validation:")
            appendLine("• main: ${if (validNso) "valid NSO0" else "missing or not an NSO0 executable"}")
            appendLine("• sdk: ${if (hasSdk) "found" else "not found"}")
            appendLine("• subsdk0: ${if (hasSubsdk) "found" else "not found"}")
            appendLine("• romfs.bin: ${if (hasRomfs) "found" else "not found"}")
            appendLine("• generated C++: ${cpp.size} source files found")
            appendLine("")
            appendLine(if (validNso && hasRomfs && hasSdk && hasSubsdk)
                "Input layout looks suitable for the next recompiler stage."
                else "Input layout is incomplete. Check the manifest and add the missing already-decrypted files.")
            appendLine("")
            appendLine("IMPORTANT: this version stages files and performs static NSO segment/opcode-family analysis on-device. It does not yet lift instructions into C++, compile generated code at runtime, or provide the full game GPU/audio/Horizon runtime. It therefore cannot produce a playable native port yet.")
            appendLine("Analysis: ${analysisFile.absolutePath.takeIf { analysisFile.exists() } ?: "not available"}\nManifest: ${File(workspace, "BUILD-MANIFEST.txt").absolutePath}")
        }
    }

    private fun scan(context: Context, tree: Uri, parent: Uri, prefix: String, depth: Int, out: MutableList<Item>) {
        require(depth <= MAX_DEPTH) { "Folder nesting exceeds $MAX_DEPTH levels" }
        require(out.size < MAX_FILES) { "Folder contains too many files (limit $MAX_FILES)" }
        val cr = context.contentResolver
        val parentId = DocumentsContract.getDocumentId(parent)
        val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parentId)
        val projection = arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE)
        cr.query(children, projection, null, null, null)?.use { cursor ->
            val idCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val nameCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val mimeCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_MIME_TYPE)
            val sizeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
            while (cursor.moveToNext()) {
                val id = cursor.getString(idCol)
                val name = cursor.getString(nameCol) ?: continue
                if (name == "." || name == ".." || name.contains('/') || name.contains('\\')) continue
                val child = DocumentsContract.buildDocumentUriUsingTree(tree, id)
                val rel = if (prefix.isEmpty()) name else "$prefix/$name"
                if (cursor.getString(mimeCol) == DocumentsContract.Document.MIME_TYPE_DIR) {
                    scan(context, tree, child, rel, depth + 1, out)
                } else {
                    val size = if (sizeCol >= 0 && !cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else -1L
                    out += Item(rel, child, size)
                }
                require(out.size < MAX_FILES) { "Folder contains too many files (limit $MAX_FILES)" }
            }
        } ?: throw IllegalStateException("Android could not list the selected folder")
    }
}
