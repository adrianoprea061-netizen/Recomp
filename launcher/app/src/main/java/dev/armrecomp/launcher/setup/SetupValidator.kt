package dev.armrecomp.launcher.setup

import android.content.Context
import android.net.Uri
import android.os.StatFs
import android.provider.OpenableColumns
import androidx.documentfile.provider.DocumentFile
import java.io.DataInputStream

sealed class RomFsSource {
    data class SingleImage(val romfsBinUri: Uri) : RomFsSource()
    data class SplitParts(val partUris: List<Uri>) : RomFsSource()
}

sealed class SetupRoute {
    /**
     * Route 1: 1.4.3 RomFS (single romfs.bin or split nxdumptool/hactool parts)
     * + ExeFS folder containing main, sdk, and subsdk0 (no keys needed).
     */
    data class RomFsExeFsDump(
        val exefsFolderUri: Uri,
        val romfsSource: RomFsSource
    ) : SetupRoute()

    /**
     * Route 2: Base 1.0.0 XCI/NSP + 1.4.3 Update NSP + prod.keys (Lockpick_RCM),
     * decrypted and merged on the device.
     */
    data class XciNspWithUpdateAndKeys(
        val baseGameUri: Uri,
        val updateNspUri: Uri,
        val prodKeysUri: Uri
    ) : SetupRoute()
}

sealed class ValidationResult {
    data class Valid(
        val summary: String,
        val resolvedExefsMap: Map<String, Uri> = emptyMap(),
        val resolvedRomfsParts: List<Uri> = emptyList()
    ) : ValidationResult()

    data class Rejected(val field: String, val reason: String) : ValidationResult()
}

object SetupValidator {

    private const val MIN_FREE_BYTES = 20L * 1024 * 1024 * 1024 // 20 GB workspace + merged 1.4.3 output
    private val REQUIRED_EXEFS_MODULES = listOf("main", "sdk", "subsdk0")
    private val OPTIONAL_EXEFS_MODULES = listOf("rtld", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "main.npdm")

    fun validateBeforeWrite(context: Context, route: SetupRoute): ValidationResult {
        val stat = StatFs(context.filesDir.absolutePath)
        if (stat.availableBytes < MIN_FREE_BYTES) {
            val freeGb = stat.availableBytes / (1024.0 * 1024.0 * 1024.0)
            return ValidationResult.Rejected(
                "Storage",
                "Not enough internal free space (%.1f GB available; at least 20.0 GB required).".format(freeGb)
            )
        }

        return when (route) {
            is SetupRoute.RomFsExeFsDump -> validateDumpRoute(context, route)
            is SetupRoute.XciNspWithUpdateAndKeys -> validatePackageRoute(context, route)
        }
    }

    private fun validateDumpRoute(context: Context, route: SetupRoute.RomFsExeFsDump): ValidationResult {
        val exefsDir = DocumentFile.fromTreeUri(context, route.exefsFolderUri)
            ?: return ValidationResult.Rejected("ExeFS Folder", "Unable to open selected ExeFS directory.")

        if (!exefsDir.isDirectory) {
            return ValidationResult.Rejected("ExeFS Folder", "Selected item is not a folder.")
        }

        val childrenByName = exefsDir.listFiles()
            .filter { it.isFile && it.name != null }
            .associateBy { it.name!!.lowercase() }

        val resolvedExefs = mutableMapOf<String, Uri>()

        for (reqName in REQUIRED_EXEFS_MODULES) {
            val doc = childrenByName[reqName]
                ?: return ValidationResult.Rejected(
                    "ExeFS ($reqName)",
                    "Missing required '$reqName' binary in ExeFS folder. Expected at least: main, sdk, subsdk0."
                )
            val magic = readMagic4(context, doc.uri)
            if (magic != "NSO0") {
                return ValidationResult.Rejected(
                    "ExeFS ($reqName)",
                    "'$reqName' is not a valid decrypted NSO0 executable (header was '${magic ?: "EOF"}')."
                )
            }
            if (doc.length() < 64 * 1024L) {
                return ValidationResult.Rejected(
                    "ExeFS ($reqName)",
                    "'$reqName' is truncated (${doc.length()} bytes)."
                )
            }
            resolvedExefs[reqName] = doc.uri
        }

        for (optName in OPTIONAL_EXEFS_MODULES) {
            childrenByName[optName]?.let { doc ->
                resolvedExefs[optName] = doc.uri
            }
        }

        val orderedRomfsParts: List<Uri>
        val totalRomfsBytes: Long

        when (val src = route.romfsSource) {
            is RomFsSource.SingleImage -> {
                val size = queryFileSize(context, src.romfsBinUri)
                if (size in 1 until (1024L * 1024L * 1024L)) {
                    return ValidationResult.Rejected(
                        "RomFS (romfs.bin)",
                        "File is too small (${size / (1024 * 1024)} MB) to be the complete 1.4.3 RomFS image."
                    )
                }
                orderedRomfsParts = listOf(src.romfsBinUri)
                totalRomfsBytes = size
            }
            is RomFsSource.SplitParts -> {
                if (src.partUris.size < 2) {
                    return ValidationResult.Rejected(
                        "RomFS Split Parts",
                        "Select all split RomFS part files (e.g., romfs.bin.00, .01, ... or 00, 01, ...)."
                    )
                }
                val namedParts = src.partUris.map { uri ->
                    val name = queryDisplayName(context, uri) ?: uri.lastPathSegment ?: ""
                    name to uri
                }.sortedBy { it.first }

                var sum = 0L
                for ((idx, pair) in namedParts.withIndex()) {
                    val (name, uri) = pair
                    val partSize = queryFileSize(context, uri)
                    if (partSize <= 0L) {
                        return ValidationResult.Rejected(
                            "RomFS Part '$name'",
                            "Part #${idx + 1} ($name) is empty or unreadable."
                        )
                    }
                    sum += partSize
                }
                if (sum < 1024L * 1024L * 1024L) {
                    return ValidationResult.Rejected(
                        "RomFS Split Parts",
                        "Combined size of ${namedParts.size} parts is only ${sum / (1024 * 1024)} MB; ensure all split parts are selected."
                    )
                }
                orderedRomfsParts = namedParts.map { it.second }
                totalRomfsBytes = sum
            }
        }

        val romfsGb = totalRomfsBytes / (1024.0 * 1024.0 * 1024.0)
        return ValidationResult.Valid(
            summary = "Verified ExeFS (${resolvedExefs.keys.joinToString()}) + 1.4.3 RomFS (%.2f GB across ${orderedRomfsParts.size} file(s)).".format(romfsGb),
            resolvedExefsMap = resolvedExefs,
            resolvedRomfsParts = orderedRomfsParts
        )
    }

    private fun validatePackageRoute(context: Context, route: SetupRoute.XciNspWithUpdateAndKeys): ValidationResult {
        val baseFormat = inspectSwitchContainer(context, route.baseGameUri)
            ?: return ValidationResult.Rejected(
                "Base Game (1.0.0)",
                "Invalid container. Pick the base 1.0.0 game dump as .xci (HEAD) or .nsp (PFS0)."
            )
        val baseSize = queryFileSize(context, route.baseGameUri)
        if (baseSize in 1 until (10L * 1024 * 1024 * 1024)) {
            return ValidationResult.Rejected(
                "Base Game (1.0.0)",
                "File is only ${baseSize / (1024 * 1024)} MB—this looks like an update or DLC rather than the 1.0.0 base game (~13+ GB)."
            )
        }

        if (route.updateNspUri == route.baseGameUri) {
            return ValidationResult.Rejected(
                "1.4.3 Update NSP",
                "Update file cannot be the same file as the base 1.0.0 game."
            )
        }
        val updateFormat = inspectSwitchContainer(context, route.updateNspUri)
        if (updateFormat != "NSP") {
            return ValidationResult.Rejected(
                "1.4.3 Update NSP",
                "Expected a Nintendo Switch update .nsp (PFS0) file, found ${updateFormat ?: "unrecognized file"}."
            )
        }
        val updateSize = queryFileSize(context, route.updateNspUri)
        if (updateSize in 1 until (100L * 1024 * 1024)) {
            return ValidationResult.Rejected(
                "1.4.3 Update NSP",
                "Update NSP is too small (${updateSize / (1024 * 1024)} MB) to be the 1.4.3 update."
            )
        }

        val keysText = try {
            context.contentResolver.openInputStream(route.prodKeysUri)?.bufferedReader()?.use { it.readText() }
        } catch (_: Exception) {
            null
        } ?: return ValidationResult.Rejected("prod.keys", "Cannot read prod.keys file.")

        val keys = parseKeyFile(keysText)
        val headerKey = keys["header_key"]
            ?: return ValidationResult.Rejected("prod.keys", "Missing 'header_key'. Dump your console keys with Lockpick_RCM.")
        if (headerKey.length != 64 || !headerKey.all { it.isDigit() || it.lowercaseChar() in 'a'..'f' }) {
            return ValidationResult.Rejected("prod.keys", "Invalid 'header_key' length (${headerKey.length}; expected 64 hex characters).")
        }
        if (keys.keys.none { it.startsWith("key_area_key_application_") }) {
            return ValidationResult.Rejected("prod.keys", "Missing 'key_area_key_application_*' entries required to decrypt game NCAs.")
        }

        return ValidationResult.Valid(
            summary = "Verified Base 1.0.0 ($baseFormat) + 1.4.3 Update (NSP) + prod.keys (${keys.size} keys)."
        )
    }

    private fun readMagic4(context: Context, uri: Uri): String? = try {
        context.contentResolver.openInputStream(uri)?.use { stream ->
            val buf = ByteArray(4)
            if (stream.read(buf) < 4) null else String(buf, Charsets.US_ASCII)
        }
    } catch (_: Exception) {
        null
    }

    private fun inspectSwitchContainer(context: Context, uri: Uri): String? = try {
        context.contentResolver.openInputStream(uri)?.use { stream ->
            val buf = ByteArray(0x104)
            val n = DataInputStream(stream).run {
                var off = 0
                while (off < buf.size) {
                    val r = stream.read(buf, off, buf.size - off)
                    if (r <= 0) break
                    off += r
                }
                off
            }
            when {
                n >= 4 && String(buf, 0, 4, Charsets.US_ASCII) == "PFS0" -> "NSP"
                n >= 0x104 && String(buf, 0x100, 4, Charsets.US_ASCII) == "HEAD" -> "XCI"
                else -> null
            }
        }
    } catch (_: Exception) {
        null
    }

    private fun parseKeyFile(text: String): Map<String, String> {
        val out = mutableMapOf<String, String>()
        text.lineSequence().forEach { line ->
            val clean = line.substringBefore('#').trim()
            val eq = clean.indexOf('=')
            if (eq > 0) {
                out[clean.substring(0, eq).trim().lowercase()] = clean.substring(eq + 1).trim()
            }
        }
        return out
    }

    private fun queryFileSize(context: Context, uri: Uri): Long {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)?.use { c ->
            if (c.moveToFirst() && !c.isNull(0)) return c.getLong(0)
        }
        return -1L
    }

    private fun queryDisplayName(context: Context, uri: Uri): String? {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst() && !c.isNull(0)) return c.getString(0)
        }
        return null
    }
}
