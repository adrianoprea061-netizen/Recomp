package dev.armrecomp.launcher

import android.app.Activity
import android.os.Bundle
import android.content.Intent
import android.net.Uri
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.util.concurrent.Executors

class MainActivity : Activity() {
    private val io = Executors.newSingleThreadExecutor()
    private val selected = mutableMapOf<Int, Uri>()
    private lateinit var report: TextView
    private val nsp = 10
    private val assets = 13
    private val module = 14

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(28, 34, 28, 24)
            setBackgroundColor(0xFF111722.toInt())
        }
        fun heading(s: String, size: Float) = TextView(this).apply {
            text = s; textSize = size; setTextColor(0xFFFFFFFF.toInt())
            setPadding(0, 8, 0, 10)
        }
        panel.addView(heading("ARM Recomp Launcher", 25f))
        panel.addView(heading("On-device import and recompilation workspace", 14f))
        button(panel, "Choose NSP container") { choose(nsp) }
        button(panel, "Choose already-accessible game assets folder") { chooseFolder(assets) }
        button(panel, "Validate selected inputs") { validateInputs() }
        button(panel, "Inspect NSP / conversion readiness") { inspectNsp() }
        button(panel, "Game files") { startActivity(Intent(this, GameFilesActivity::class.java)) }
        button(panel, "Guided setup (already-decrypted dump)") {
            startActivity(Intent(this, GuidedSetupActivity::class.java))
        }
        button(panel, "Diagnostics & graphics test") { startActivity(Intent(this, DiagnosticsActivity::class.java)) }
        button(panel, "Run engine self-test") { selfTest() }
        button(panel, "Import and load compiled ARM64 module (.so)") { choose(module) }
        button(panel, "Generated module status") { report.text = if (NativeBridge.loaded) NativeBridge.generatedModuleStatus() else "Native library unavailable." }
        button(panel, "Run recompiled game (image.bin)") { runGame() }
        button(panel, "Analyze and prepare decrypted dump on-device") { buildOnDevice() }
        button(panel, "Prepare recompilation job") { prepareJob() }
        button(panel, "Clear report") { report.text = "No report." }
        panel.addView(heading("Local report", 19f))
        report = TextView(this).apply {
            text = "Choose files to begin."; textSize = 13f
            setTextColor(0xFFE0E7F0.toInt()); setTextIsSelectable(true)
        }
        panel.addView(report)
        setContentView(ScrollView(this).apply { addView(panel) })
    }

    private fun button(parent: LinearLayout, title: String, action: () -> Unit) {
        parent.addView(Button(this).apply {
            text = title; isAllCaps = false; setOnClickListener { action() }
        }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
    }

    private fun choose(code: Int) {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE); type = "*/*"
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(i, code)
    }

    private fun chooseFolder(code: Int) {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        startActivityForResult(i, code)
    }

    @Deprecated("Legacy callback retained for broad Android compatibility")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        val flags = data.flags and (Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
        try { contentResolver.takePersistableUriPermission(uri, flags) } catch (_: Exception) {}
        selected[requestCode] = uri
        if (requestCode == module) {
            importAndLoadModule(uri)
        } else {
            report.text = "${label(requestCode)} selected. URI permission saved for future app sessions.\nRun Validate selected inputs."
        }
    }

    private fun label(code: Int) = when (code) {
        nsp -> "NSP"; assets -> "Assets folder"; module -> "Compiled ARM64 module"
        else -> "File"
    }

    private fun importAndLoadModule(uri: Uri) {
        if (!NativeBridge.loaded) { report.text = "Native ARM64 library is unavailable on this device."; return }
        report.text = "Copying module into app-private storage..."
        io.execute {
            val result = try {
                val pickedName = displayName(uri)
                if (!pickedName.endsWith(".so", ignoreCase = true)) throw java.io.IOException("Select a compiled .so module")
                val dir = java.io.File(filesDir, "modules").apply { mkdirs() }
                val target = java.io.File(dir, "generated-game.so")
                contentResolver.openInputStream(uri)?.use { input ->
                    target.outputStream().use { output -> input.copyTo(output) }
                } ?: throw java.io.IOException("Could not open selected module")
                if (target.length() < 4096L) throw java.io.IOException("Selected file is too small to be a native module")
                NativeBridge.loadGeneratedModule(target.canonicalPath)
            } catch (e: Exception) { "Module import/load failed: ${e.message ?: e.javaClass.simpleName}" }
            runOnUiThread { report.text = result }
        }
    }

    private fun validateInputs() {
        io.execute {
            val lines = mutableListOf<String>()
            listOf(nsp, assets).forEach { code ->
                val uri = selected[code]
                if (uri == null) {
                    lines += "${label(code)}: not selected"
                } else if (code == assets) {
                    lines += "Assets folder: selected; Android granted access."
                } else {
                    val name = displayName(uri)
                    val size = try { contentResolver.openFileDescriptor(uri, "r")?.use { it.statSize } ?: -1L } catch (_: Exception) { -1L }
                    val readable = try { contentResolver.openInputStream(uri)?.use { it.read() >= -1 } ?: false } catch (_: Exception) { false }
                    lines += "${label(code)}: $name | ${if (size >= 0) "$size bytes" else "size unavailable"} | ${if (readable) "readable" else "not readable"}"
                }
            }
            lines += ""
            lines += "Security note: this validation checks selection, access and basic file metadata only. It does not read cryptographic keys or decrypt game containers."
            runOnUiThread { report.text = lines.joinToString("\n") }
        }
    }

    private fun inspectNsp() {
        val uri = selected[nsp]
        if (uri == null) { report.text = "Choose an NSP first."; return }
        report.text = "Inspecting PFS0 directory on device..."
        io.execute {
            val result = try {
                if (NativeBridge.loaded) {
                    // Native reader: 64-bit offsets via pread, no whole-file buffering.
                    val fd = contentResolver.openFileDescriptor(uri, "r")?.detachFd()
                    if (fd == null) "Could not open NSP." else NativeBridge.listPfs0(fd)
                } else {
                    contentResolver.openInputStream(uri)?.use { Pfs0Inspector.inspect(it) } ?: "Could not open NSP."
                }
            } catch (e: Exception) { "Inspection failed: ${e.message ?: e.javaClass.simpleName}" }
            val guidance = when {
                result.contains("NCA archives:") && result.contains("not a ready-to-mount romfs.bin", ignoreCase = true) ->
                    "\n\nNEXT STEP\nThis NSP is a container of NCA archives. Eden opening it does not make those payloads plain files for this app. To continue, import an already-accessible RomFS image/folder and ExeFS files using Game files."
                result.contains("possible plain asset entries", ignoreCase = true) ->
                    "\n\nNEXT STEP\nThe directory contains filenames that may represent plain assets. This screen only inspects the directory; it does not extract or validate those payloads. Use Game files to import separately prepared, accessible files."
                else ->
                    "\n\nNEXT STEP\nNo ready-to-mount RomFS/ExeFS set was confirmed. Use Game files to select an already-prepared RomFS image/folder and executable files."
            }
            runOnUiThread { report.text = result + guidance }
        }
    }


    private fun buildOnDevice() {
        val folder = selected[assets]
        if (folder == null) { report.text = "Choose your decrypted dump folder first (Game files folder)."; return }
        report.text = "Scanning decrypted dump and preparing an on-device build workspace…"
        io.execute {
            val result = try { DeviceBuildJob.prepare(this, folder) }
                catch (e: Exception) { "Build preparation failed: ${e.message ?: e.javaClass.simpleName}" }
            runOnUiThread { report.text = result }
        }
    }

    private fun runGame() {
        report.text = "Starting..."
        GameRunner.start(this) { msg -> runOnUiThread { report.text = msg } }
    }

    private fun selfTest() {
        report.text = if (NativeBridge.loaded) NativeBridge.engineStatus() + "\n\n" + NativeBridge.runSelfTests()
                      else "Native library not loaded (arm64-v8a device required)."
    }

    private fun prepareJob() {
        val folder = selected[assets]
        if (folder == null) {
            report.text = "Select an already-accessible assets folder first. This scaffold accepts authorized, already-decrypted assets or homebrew project data."
            return
        }
        report.text = RecompileJob.describe(folder.toString())
    }

    private fun displayName(uri: Uri): String =
        contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) ?: "selected file" else "selected file"
        } ?: "selected file"

    override fun onDestroy() {
        io.shutdown()
        super.onDestroy()
    }
}
<activity android:name=".GraphicsSettingsActivity" android:exported="false" />
<service
    android:name=".setup.SetupForegroundService"
    android:exported="false"
    android:foregroundServiceType="dataSync" />
    
