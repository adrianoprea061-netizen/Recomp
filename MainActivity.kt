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
    private val firmware = 11
    private val keys = 12
    private val assets = 13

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
        button(panel, "Choose firmware file / folder") { choose(firmware) }
        button(panel, "Choose prod.keys file") { choose(keys) }
        button(panel, "Choose already-accessible game assets folder") { chooseFolder(assets) }
        button(panel, "Validate selected inputs") { validateInputs() }
        button(panel, "Inspect NSP directory") { inspectNsp() }
        button(panel, "Run engine self-test") { selfTest() }
        button(panel, "Run recompiled game (image.bin)") { runGame() }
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
        report.text = "${label(requestCode)} selected. URI permission saved for future app sessions.\nRun Validate selected inputs."
    }

    private fun label(code: Int) = when (code) {
        nsp -> "NSP"; firmware -> "Firmware"; keys -> "prod.keys"; assets -> "Assets folder"
        else -> "File"
    }

    private fun validateInputs() {
        io.execute {
            val lines = mutableListOf<String>()
            listOf(nsp, firmware, keys, assets).forEach { code ->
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
            lines += "Security note: this validation checks selection, access and basic file metadata only. It does not inspect, display, or use cryptographic key values."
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
            runOnUiThread { report.text = result }
        }
    }

    private fun runGame() {
        if (!NativeBridge.loaded) { report.text = "Native library not loaded (arm64-v8a device required)."; return }
        val image = java.io.File(getExternalFilesDir(null), "image.bin")
        val n = NativeBridge.functionCount()
        if (n == 0) { report.text = "No recompiled functions are linked into this build. Run the recompiler on a PC, then tools/prepare_android.py, then rebuild."; return }
        if (!image.exists()) { report.text = "$n functions linked. image.bin not found. Copy it to:\n${image.absolutePath}"; return }
        report.text = "$n functions linked. Running..."
        io.execute {
            val msg = try { NativeBridge.runGame(image.absolutePath, 0x08000000L) } catch (e: Throwable) { "failed: ${e.message}" }
            runOnUiThread { report.text = msg }
        }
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
