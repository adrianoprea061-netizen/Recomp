package dev.armrecomp.launcher.setup

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import dev.armrecomp.launcher.NativeBridge
import java.io.File

object SetupValidator {
    data class PickedEntry(val name: String, val uri: Uri, val size: Long)

    data class ValidationResult(
        val ok: Boolean,
        val summary: String,
        val exefsEntries: List<PickedEntry> = emptyList(),
        val romfsEntries: List<PickedEntry> = emptyList(),
        val totalBytes: Long = 0L
    )

    private const val MIN_NSO_BYTES = 64L * 1024L
    private const val MAX_EXEFS_FILES = 256

    fun validateDecryptedRoute(
        context: Context,
        exefsTree: Uri,
        singleRomfs: Uri?,
        splitRomfs: List<Uri>
    ): ValidationResult {
        val exefsEntries = listTreeFiles(context, exefsTree)
        val byName = exefsEntries.associateBy { it.name.lowercase() }
        for (req in listOf("main", "sdk", "subsdk0")) {
            val item = byName[req]
                ?: return ValidationResult(false, "ExeFS is missing '$req' (expected main, sdk, and subsdk0).")
            if (item.size in 0 until MIN_NSO_BYTES) {
                return ValidationResult(false, "ExeFS/$req is too small to be a valid NSO0 executable.")
            }
            if (readMagic(context, item.uri) != "NSO0") {
                return ValidationResult(false, "ExeFS/$req does not start with NSO0 magic.")
            }
        }

        if (singleRomfs == null && splitRomfs.size < 2) {
            return ValidationResult(false, "Select a single romfs.bin or at least two ordered split parts.")
        }

        val romfsEntries = if (singleRomfs != null) {
            listOf(PickedEntry(displayName(context, singleRomfs), singleRomfs, querySize(context, singleRomfs)))
        } else {
            splitRomfs.map { PickedEntry(displayName(context, it), it, querySize(context, it)) }
                .sortedBy { naturalSortKey(it.name) }
        }
        if (romfsEntries.any { it.size == 0L }) {
            return ValidationResult(false, "One or more selected RomFS parts are empty (0 bytes).")
        }

        val total = exefsEntries.sumOf { it.size.coerceAtLeast(0L) } +
            romfsEntries.sumOf { it.size.coerceAtLeast(0L) }
        val summary = "ExeFS valid (${exefsEntries.size} files: main, sdk, subsdk0) · " +
            "RomFS valid (${romfsEntries.size} part(s), ${total / (1024 * 1024)} MiB total)"
        return ValidationResult(true, summary, exefsEntries, romfsEntries, total)
    }

    fun inspectContainerFile(context: Context, uri: Uri): ValidationResult {
        val name = displayName(context, uri)
        val size = querySize(context, uri)
        if (!NativeBridge.loaded) {
            return ValidationResult(false, "$name ($size bytes): native container inspector unavailable.")
        }
        val fd = context.contentResolver.openFileDescriptor(uri, "r")?.detachFd()
            ?: return ValidationResult(false, "Cannot open $name.")
        val report = if (name.endsWith(".xci", ignoreCase = true)) {
            NativeBridge.inspectXci(fd)
        } else {
            NativeBridge.listPfs0(fd)
        }
        val firstLine = report.lineSequence().firstOrNull() ?: "Container inspected"
        return ValidationResult(
            ok = false,
            summary = "$name: $firstLine. Encrypted NCA containers cannot be decrypted on-device without offline extraction; supply decrypted ExeFS + RomFS."
        )
    }

    fun validateProdKeysText(text: String): ValidationResult {
        val keys = text.lineSequence()
            .map { it.trim() }
            .filter { it.isNotEmpty() && !it.startsWith("#") && '=' in it }
            .associate {
                val idx = it.indexOf('=')
                it.substring(0, idx).trim() to it.substring(idx + 1).trim()
            }
        if (!keys.containsKey("header_key")) {
            return ValidationResult(false, "prod.keys has no header_key (dump keys again with Lockpick_RCM).")
        }
        val generations = keys.keys.count { it.startsWith("key_area_key_application_") }
        return ValidationResult(
            ok = false,
            summary = "prod.keys (header_key present, $generations key generations) — key-based NCA decryption is disabled in this launcher; use decrypted ExeFS + RomFS."
        )
    }

    fun listTreeFiles(context: Context, tree: Uri): List<PickedEntry> {
        val rootId = DocumentsContract.getTreeDocumentId(tree)
        val rootDoc = DocumentsContract.buildDocumentUriUsingTree(tree, rootId)
        val childUri = DocumentsContract.buildChildDocumentsUriUsingTree(
            tree, DocumentsContract.getDocumentId(rootDoc)
        )
        val projection = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE
        )
        val result = mutableListOf<PickedEntry>()
        context.contentResolver.query(childUri, projection, null, null, null)?.use { cursor ->
            val idCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val nameCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val mimeCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_MIME_TYPE)
            val sizeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
            while (cursor.moveToNext()) {
                val name = cursor.getString(nameCol) ?: continue
                if (cursor.getString(mimeCol) == DocumentsContract.Document.MIME_TYPE_DIR) continue
                if (name == "." || name == ".." || name.contains('/') || name.contains('\\')) continue
                val docUri = DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(idCol))
                val size = if (sizeCol >= 0 && !cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else querySize(context, docUri)
                result += PickedEntry(name, docUri, size)
                require(result.size <= MAX_EXEFS_FILES) { "ExeFS folder has too many files." }
            }
        } ?: error("Android could not list the selected ExeFS folder.")
        return result
    }

    fun readMagic(context: Context, uri: Uri): String? =
        context.contentResolver.openInputStream(uri)?.use { input ->
            val bytes = ByteArray(4)
            var off = 0
            while (off < 4) {
                val n = input.read(bytes, off, 4 - off)
                if (n <= 0) return@use null
                off += n
            }
            String(bytes, Charsets.US_ASCII)
        }

    fun querySize(context: Context, uri: Uri): Long = try {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)?.use { c ->
            if (c.moveToFirst() && !c.isNull(0)) c.getLong(0) else -1L
        } ?: -1L
    } catch (_: Exception) {
        -1L
    }

    fun displayName(context: Context, uri: Uri): String = try {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) ?: "selected file" else "selected file"
        } ?: "selected file"
    } catch (_: Exception) {
        "selected file"
    }

    fun naturalSortKey(value: String): String =
        Regex("\\d+").replace(value.lowercase()) { m ->
            m.value.toLongOrNull()?.toString()?.padStart(20, '0') ?: m.value
        }

    fun validateFileMagic(file: File): Boolean = file.isFile && file.length() > 0L
}
