package dev.armrecomp.launcher

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.os.StatFs
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.view.ViewGroup
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import java.io.FileOutputStream
import java.util.concurrent.Executors

/**
 * Guided import for already-decrypted ExeFS + RomFS files.
 *
 * This intentionally does not accept NSP/XCI + prod.keys and does not decrypt NCA content.
 * The native NSO analyzer already present in the launcher is used after staging.
 */
class GuidedSetupActivity : Activity() {
    private data class Entry(val name: String, val uri: Uri, val size: Long)

    private val io = Executors.newSingleThreadExecutor()
    @Volatile private var cancelled = false
    @Volatile private var busy = false

    private var exefsTree: Uri? = null
    private var singleRomfs: Uri? = null
    private var splitRomfs: List<Uri> = emptyList()

    private lateinit var exefsLabel: TextView
    private lateinit var romfsLabel: TextView
    private lateinit var status: TextView
    private lateinit var progress: ProgressBar
    private lateinit var chooseExefs: Button
    private lateinit var chooseRomfs: Button
    private lateinit var chooseSplit: Button
    private lateinit var start: Button
    private lateinit var cancel: Button
    private lateinit var generateCpp: CheckBox
    private lateinit var compileMobile: Button
    @Volatile private var generatedProject: File? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildUi()
    }

    private fun buildUi() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(24, 28, 24, 24)
            setBackgroundColor(0xFF101820.toInt())
        }
        fun heading(value: String, size: Float) = TextView(this).apply {
            text = value
            textSize = size
            setTextColor(0xFFF1F5F9.toInt())
            setPadding(0, 8, 0, 10)
        }
        root.addView(heading("Guided decrypted-dump setup", 23f))
        root.addView(heading(
            "Select an already-decrypted ExeFS folder and a RomFS image. " +
                "The app verifies the NSO0 executable, copies the files into private storage, " +
                "and runs the existing static NSO analyzer.",
            14f
        ))
        root.addView(heading("1. ExeFS folder", 17f))
        chooseExefs = Button(this).apply {
            text = "Choose ExeFS folder"
            setOnClickListener { openTreePicker() }
        }
        root.addView(chooseExefs, fullWidth())
        exefsLabel = label("No ExeFS folder selected")
        root.addView(exefsLabel)
        root.addView(heading("2. RomFS image", 17f))
        chooseRomfs = Button(this).apply {
            text = "Choose single romfs.bin"
            setOnClickListener { openSinglePicker() }
        }
        root.addView(chooseRomfs, fullWidth())
        chooseSplit = Button(this).apply {
            text = "Choose split RomFS parts"
            setOnClickListener { openSplitPicker() }
        }
        root.addView(chooseSplit, fullWidth())
        romfsLabel = label("No RomFS selected")
        root.addView(romfsLabel)
        root.addView(heading("3. Verify and stage", 17f))
        generateCpp = CheckBox(this).apply {
            text = "Also generate experimental C++ from main NSO (may use substantial storage/time)"
            setTextColor(0xFFF1F5F9.toInt())
            isChecked = false
        }
        root.addView(generateCpp, fullWidth())
        progress = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            progress = 0
        }
        root.addView(progress, fullWidth())
        status = label("Ready. No files have been copied.")
        root.addView(status)
        start = Button(this).apply {
            text = "Verify and prepare workspace"
            setOnClickListener { beginSetup() }
        }
        root.addView(start, fullWidth())
        cancel = Button(this).apply {
            text = "Cancel copy"
            isEnabled = false
            setOnClickListener {
                cancelled = true
                status.text = "Cancellation requested…"
            }
        }
        root.addView(cancel, fullWidth())
        compileMobile = Button(this).apply {
            text = "Compile generated C++ + runtime on this phone"
            isEnabled = false
            setOnClickListener { chooseMobileBuildFolder() }
        }
        root.addView(compileMobile, fullWidth())
        root.addView(label(
            "Mobile compilation runs entirely on this Android device using Termux clang (install Termux once; " +
                "no PC, remote server, Android Studio or PC-side NDK is required). The launcher exports " +
                "generated C++ plus the current native runtime sources and starts the local build. " +
                "No prod.keys are used and NSP/NCA files are not decrypted. The runtime is experimental; " +
                "graphics, complete Horizon services, audio and input are still missing."
        ))
        setContentView(ScrollView(this).apply { addView(root) })
    }

    private fun fullWidth() = LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
    )

    private fun label(value: String) = TextView(this).apply {
        text = value
        textSize = 13f
        setTextColor(0xFFB9C6D2.toInt())
        setPadding(4, 10, 4, 14)
        setTextIsSelectable(true)
    }

    private fun openTreePicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(intent, REQ_EXEFS)
    }

    private fun openSinglePicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(intent, REQ_ROMFS)
    }

    private fun openSplitPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(intent, REQ_SPLIT)
    }

    @Deprecated("Uses the platform document picker for broad Android compatibility")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK || data == null) return
        val flags = data.flags and (Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
        when (requestCode) {
            REQ_EXEFS -> {
                val uri = data.data ?: return
                try { contentResolver.takePersistableUriPermission(uri, flags) } catch (_: Exception) {}
                exefsTree = uri
                exefsLabel.text = "Selected ExeFS folder: $uri"
            }
            REQ_ROMFS -> {
                val uri = data.data ?: return
                try { contentResolver.takePersistableUriPermission(uri, flags) } catch (_: Exception) {}
                singleRomfs = uri
                splitRomfs = emptyList()
                romfsLabel.text = "Single RomFS image selected: ${displayName(uri)}"
            }
            REQ_MOBILE_EXPORT -> {
                val uri = data.data ?: return
                val project = generatedProject ?: run {
                    status.text = "Generated C++ project is no longer available. Run setup again."
                    return
                }
                try { contentResolver.takePersistableUriPermission(uri, flags) } catch (_: Exception) {}
                setControls(false)
                status.text = "Exporting C++ project to shared storage and starting the on-device compiler…"
                io.execute {
                    val result = try { MobileBuildBridge.exportAndLaunch(this, uri, project).message }
                    catch (e: Exception) { "Mobile build export failed: ${e.message ?: e.javaClass.simpleName}" }
                    runOnUiThread {
                        if (!isFinishing && !isDestroyed) {
                            status.text = result
                            setControls(true)
                        }
                    }
                }
            }
            REQ_SPLIT -> {
                val uris = mutableListOf<Uri>()
                data.clipData?.let { clip ->
                    for (i in 0 until clip.itemCount) clip.getItemAt(i).uri?.let(uris::add)
                } ?: data.data?.let(uris::add)
                if (uris.isEmpty()) return
                uris.forEach { uri ->
                    try { contentResolver.takePersistableUriPermission(uri, flags) } catch (_: Exception) {}
                }
                splitRomfs = uris
                singleRomfs = null
                romfsLabel.text = "${uris.size} split RomFS part(s) selected"
            }
        }
    }

    private fun beginSetup() {
        if (busy) return
        val tree = exefsTree ?: run {
            status.text = "Select the ExeFS folder first."
            return
        }
        if (singleRomfs == null && splitRomfs.isEmpty()) {
            status.text = "Select a RomFS image or all of its split parts."
            return
        }
        val requestCppGeneration = generateCpp.isChecked
        generatedProject = null
        compileMobile.isEnabled = false
        cancelled = false
        busy = true
        setControls(false)
        progress.progress = 0
        status.text = "Checking selected files…"
        io.execute {
            val result = try {
                prepareWorkspace(tree, singleRomfs, splitRomfs.toList(), requestCppGeneration)
            } catch (e: InterruptedException) {
                File(filesDir, "gemini-guided-setup").deleteRecursively()
                "Setup cancelled. Incomplete workspace was discarded."
            } catch (e: Exception) {
                File(filesDir, "gemini-guided-setup").deleteRecursively()
                "Setup failed: ${e.message ?: e.javaClass.simpleName}"
            }
            runOnUiThread {
                busy = false
                if (!isFinishing && !isDestroyed) {
                    status.text = result
                    setControls(true)
                    compileMobile.isEnabled = generatedProject?.isDirectory == true
                }
            }
        }
    }

    private fun setControls(enabled: Boolean) {
        chooseExefs.isEnabled = enabled
        chooseRomfs.isEnabled = enabled
        chooseSplit.isEnabled = enabled
        generateCpp.isEnabled = enabled
        start.isEnabled = enabled
        cancel.isEnabled = !enabled
        compileMobile.isEnabled = enabled && generatedProject?.isDirectory == true
    }

    private fun chooseMobileBuildFolder() {
        val project = generatedProject
        if (project == null || !project.isDirectory) {
            status.text = "Generate C++ first by enabling the experimental lifter and completing Guided Setup."
            return
        }
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(intent, REQ_MOBILE_EXPORT)
    }

    private fun prepareWorkspace(
        tree: Uri,
        oneRomfs: Uri?,
        manyRomfs: List<Uri>,
        shouldGenerateCpp: Boolean
    ): String {
        val exefsEntries = listTreeFiles(tree)
        val byName = exefsEntries.associateBy { it.name.lowercase() }
        val required = listOf("main", "sdk", "subsdk0")
        for (name in required) {
            val item = byName[name] ?: error("ExeFS is missing '$name'. Select the folder containing main, sdk and subsdk0.")
            if (item.size in 0 until MIN_NSO_BYTES) error("ExeFS/$name is too small to be a valid NSO executable.")
            if (readMagic(item.uri) != "NSO0") error("ExeFS/$name does not have an NSO0 header.")
        }

        if (oneRomfs == null && manyRomfs.size < 2) error("Select at least two files when using split RomFS mode.")
        val romfsEntries = if (oneRomfs != null) {
            listOf(Entry(displayName(oneRomfs), oneRomfs, querySize(oneRomfs)))
        } else {
            manyRomfs.map { Entry(displayName(it), it, querySize(it)) }
                .sortedBy { naturalSortKey(it.name) }
        }
        if (romfsEntries.isEmpty()) error("No RomFS files were selected.")
        if (romfsEntries.any { it.size == 0L }) error("One or more RomFS files are empty.")
        val knownTotal = exefsEntries.sumOf { it.size.coerceAtLeast(0L) } +
            romfsEntries.sumOf { it.size.coerceAtLeast(0L) }
        val available = StatFs(filesDir.absolutePath).availableBytes
        if (knownTotal > 0 && available < knownTotal + 128L * 1024L * 1024L) {
            error("Not enough free internal storage. Need approximately ${knownTotal / (1024 * 1024)} MiB plus 128 MiB headroom.")
        }

        val workspace = File(filesDir, "gemini-guided-setup")
        if (workspace.exists() && !workspace.deleteRecursively()) error("Could not clear the previous setup workspace.")
        val exefsOut = File(workspace, "exefs").apply { mkdirs() }
        val romfsOut = File(workspace, "romfs").apply { mkdirs() }
        var completed = 0L
        val total = (knownTotal).coerceAtLeast(1L)

        for (item in exefsEntries) {
            checkCancelled()
            val safeName = safeFileName(item.name)
            val dest = File(exefsOut, safeName)
            completed = copyUri(item.uri, dest, completed, total, "Copying ExeFS/$safeName")
        }

        val romfsDest = File(romfsOut, "romfs.bin")
        FileOutputStream(romfsDest, false).use { out ->
            val buffer = ByteArray(1024 * 1024)
            for ((index, item) in romfsEntries.withIndex()) {
                checkCancelled()
                contentResolver.openInputStream(item.uri)?.use { input ->
                    while (true) {
                        checkCancelled()
                        val count = input.read(buffer)
                        if (count < 0) break
                        out.write(buffer, 0, count)
                        completed += count
                        val pct = ((completed * 100L) / total).toInt().coerceIn(0, 99)
                        updateProgress(pct, "Assembling RomFS (${index + 1}/${romfsEntries.size})…")
                    }
                } ?: error("Cannot read RomFS source: ${item.name}")
            }
        }

        val stagedMain = File(exefsOut, "main")
        if (romfsDest.length() <= 0L) error("The selected RomFS source produced an empty image.")
        val romfsValidation = if (NativeBridge.loaded) {
            val pfd = ParcelFileDescriptor.open(romfsDest, ParcelFileDescriptor.MODE_READ_ONLY)
            val result = NativeBridge.inspectRomFs(pfd.detachFd())
            if (!result.startsWith("RomFS valid:")) error("RomFS validation failed: $result")
            result
        } else {
            "Native RomFS validation unavailable: native ARM64 library is not loaded."
        }
        val analysis = if (NativeBridge.loaded) {
            try { NativeBridge.analyzeNso(stagedMain.absolutePath) }
            catch (e: Exception) { "NSO analysis unavailable: ${e.message ?: e.javaClass.simpleName}" }
        } else {
            "NSO analysis unavailable: native ARM64 library is not loaded on this device."
        }
        File(workspace, "NSO-ANALYSIS.txt").writeText(analysis)

        // Run the native AArch64 -> C++ lifter on the staged, already-decrypted main NSO.
        // This emits source and a relocated image only; it does not compile or boot the game.
        val generatedDir = File(workspace, "native-project")
        var liftSucceeded = false
        var liftMessage = when {
            !shouldGenerateCpp -> "Skipped by user; enable experimental C++ generation to run the lifter."
            !NativeBridge.loaded -> "Skipped: native library is not loaded."
            else -> "Not started."
        }
        if (shouldGenerateCpp && NativeBridge.loaded && stagedMain.isFile) {
            updateProgress(1, "Starting on-device AArch64-to-C++ translation…")
            liftSucceeded = NativeBridge.liftNsoToCpp(
                stagedMain.absolutePath,
                generatedDir.absolutePath,
                0x08000000L,
                400
            ) { percent, message ->
                updateProgress(percent, message)
                !cancelled
            }
            if (cancelled) throw InterruptedException()
            liftMessage = if (liftSucceeded) {
                "Generated C++ source and relocated image; see native-project/LIFT-REPORT.txt."
            } else {
                "Lifting failed. Check native logs and the NSO input; no compiled library was produced."
            }
        }
        generatedProject = if (liftSucceeded && File(generatedDir, "src/table.cpp").isFile &&
            File(generatedDir, "image.bin").isFile) generatedDir else null
        val liftReport = File(generatedDir, "LIFT-REPORT.txt")
        val manifest = buildString {
            appendLine("ARM Recomp Launcher guided setup")
            appendLine("Input: user-supplied, already-decrypted files")
            appendLine("ExeFS files staged: ${exefsEntries.size}")
            appendLine("RomFS source parts: ${romfsEntries.size}")
            appendLine("RomFS output bytes: ${romfsDest.length()}")
            appendLine("main NSO0 header: valid")
            appendLine("sdk NSO0 header: valid")
            appendLine("subsdk0 NSO0 header: valid")
            appendLine("Native analyzer loaded: ${NativeBridge.loaded}")
            appendLine("RomFS validation: ${romfsValidation.lineSequence().firstOrNull() ?: "not available"}")
            appendLine()
            appendLine("No keys were read. No NSP/XCI/NCA content was decrypted.")
            appendLine("C++ generation requested: $shouldGenerateCpp")
            appendLine("NSO-to-C++ lifting succeeded: $liftSucceeded")
            appendLine("Lifter result: $liftMessage")
            appendLine("Lifter report: ${liftReport.exists()}")
            appendLine("Generated image.bin: ${File(generatedDir, "image.bin").exists()}")
            appendLine("Generated source chunks: ${File(generatedDir, "src").listFiles()?.count { it.name.endsWith(".cpp") } ?: 0}")
            appendLine()
            appendLine("Generated C++ has not been compiled or executed.")
            appendLine("AArch64 decoder coverage is not proof of correct game behavior.")
            appendLine("The graphics, audio, input and full Horizon service runtime remain incomplete.")
        }
        File(workspace, "SETUP-MANIFEST.txt").writeText(manifest)
        File(workspace, "setup-status.txt").writeText(
            when {
                liftSucceeded -> "CPP_GENERATED_NOT_COMPILED"
                shouldGenerateCpp -> "INPUTS_STAGED_LIFT_FAILED_OR_UNAVAILABLE"
                else -> "INPUTS_STAGED_ANALYSIS_ONLY"
            }
        )
        updateProgress(100, "Import and analysis finished.")
        return buildString {
            appendLine("DECRYPTED DUMP IMPORT COMPLETE")
            appendLine("Workspace: ${workspace.absolutePath}")
            appendLine("ExeFS files copied: ${exefsEntries.size}")
            appendLine("RomFS bytes: ${romfsDest.length()}")
            appendLine("NSO analyzer: ${if (NativeBridge.loaded) "ran; see NSO-ANALYSIS.txt" else "not available"}")
            appendLine("RomFS validation: ${romfsValidation.lineSequence().firstOrNull() ?: "not available"}")
            appendLine("AArch64 lifter: ${if (liftSucceeded) "generated C++ source" else if (shouldGenerateCpp) "failed or unavailable" else "not requested"}")
            appendLine("Lifter report: ${if (liftReport.exists()) liftReport.absolutePath else "not available"}")
            appendLine()
            append("Generated source is not compiled or playable. The full BOTW runtime is still incomplete.")
        }
    }

    private fun listTreeFiles(tree: Uri): List<Entry> {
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
        val result = mutableListOf<Entry>()
        contentResolver.query(childUri, projection, null, null, null)?.use { cursor ->
            val idCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val nameCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val mimeCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_MIME_TYPE)
            val sizeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
            while (cursor.moveToNext()) {
                val name = cursor.getString(nameCol) ?: continue
                if (cursor.getString(mimeCol) == DocumentsContract.Document.MIME_TYPE_DIR) continue
                if (name == "." || name == ".." || name.contains('/') || name.contains('\\')) continue
                val size = if (sizeCol >= 0 && !cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else querySize(
                    DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(idCol))
                )
                result += Entry(name, DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(idCol)), size)
                require(result.size <= MAX_EXEFS_FILES) { "ExeFS folder has too many files (limit $MAX_EXEFS_FILES)." }
            }
        } ?: error("Android could not list the selected ExeFS folder.")
        return result
    }

    private fun copyUri(uri: Uri, dest: File, completedBefore: Long, total: Long, label: String): Long {
        var completed = completedBefore
        dest.parentFile?.mkdirs()
        contentResolver.openInputStream(uri)?.use { input ->
            FileOutputStream(dest).use { output ->
                val buffer = ByteArray(1024 * 1024)
                while (true) {
                    checkCancelled()
                    val count = input.read(buffer)
                    if (count < 0) break
                    output.write(buffer, 0, count)
                    completed += count
                    updateProgress(((completed * 100L) / total).toInt().coerceIn(0, 99), label)
                }
            }
        } ?: error("Cannot read selected file: $uri")
        return completed
    }

    private fun readMagic(uri: Uri): String? = contentResolver.openInputStream(uri)?.use { input ->
        val bytes = ByteArray(4)
        var offset = 0
        while (offset < bytes.size) {
            val n = input.read(bytes, offset, bytes.size - offset)
            if (n <= 0) return@use null
            offset += n
        }
        String(bytes, Charsets.US_ASCII)
    }

    private fun querySize(uri: Uri): Long = try {
        contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst() && !cursor.isNull(0)) cursor.getLong(0) else -1L
        } ?: -1L
    } catch (_: Exception) { -1L }

    private fun displayName(uri: Uri): String = try {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) cursor.getString(0) ?: "selected file" else "selected file"
        } ?: "selected file"
    } catch (_: Exception) { "selected file" }

    private fun safeFileName(name: String): String {
        require(name.isNotBlank() && name != "." && name != ".." &&
            !name.contains('/') && !name.contains('\\')) { "Invalid ExeFS filename." }
        return name
    }

    private fun naturalSortKey(value: String): String =
        Regex("\\d+").replace(value.lowercase()) { match ->
            match.value.toLongOrNull()?.toString()?.padStart(20, '0') ?: match.value
        }

    private fun checkCancelled() {
        if (cancelled || Thread.currentThread().isInterrupted) throw InterruptedException()
    }

    private fun updateProgress(percent: Int, message: String) {
        runOnUiThread {
            if (!isFinishing) {
                progress.progress = percent
                status.text = message
            }
        }
    }

    override fun onDestroy() {
        cancelled = true
        io.shutdownNow()
        super.onDestroy()
    }

    companion object {
        private const val REQ_EXEFS = 501
        private const val REQ_ROMFS = 502
        private const val REQ_SPLIT = 503
        private const val REQ_MOBILE_EXPORT = 504
        private const val MIN_NSO_BYTES = 64L * 1024L
        private const val MAX_EXEFS_FILES = 256
    }
}
