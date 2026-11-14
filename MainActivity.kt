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

class MainActivity : Activity() {
    private var nspUri: Uri? = null
    private lateinit var report: TextView
    private val reqNsp = 10
    private val reqFirmware = 11
    private val reqKeys = 12

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(28, 36, 28, 24)
            setBackgroundColor(0xFF111722.toInt())
        }
        fun heading(s: String, size: Float) = TextView(this).apply {
            text = s; textSize = size; setTextColor(0xFFFFFFFF.toInt())
            setPadding(0, 8, 0, 12)
        }
        panel.addView(heading("ARM Recomp Launcher", 25f))
        panel.addView(heading("Local file inspection • ARM64 integration scaffold", 14f))
        button(panel, "Select NSP file") { choose(reqNsp) }
        button(panel, "Select firmware (selection check only)") { choose(reqFirmware) }
        button(panel, "Select keys file (selection check only)") { choose(reqKeys) }
        button(panel, "Inspect NSP / PFS0") { inspect() }
        button(panel, "Clear report") { report.text = "No report." }
        panel.addView(heading("Report", 19f))
        report = TextView(this).apply {
            text = "No file selected."; textSize = 13f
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
        }
        startActivityForResult(i, code)
    }

    @Deprecated("Legacy callback retained for broad Android compatibility")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        try { contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) } catch (_: Exception) {}
        val name = displayName(uri)
        when (requestCode) {
            reqNsp -> { nspUri = uri; report.text = "NSP selected: $name\nTap Inspect NSP / PFS0." }
            reqFirmware -> report.text = "Firmware file selected: $name\nSelection recorded. This build does not install, decrypt, or process firmware."
            reqKeys -> report.text = "Keys file selected: $name\nSelection recorded only. Key contents are not read, displayed, or used."
        }
    }

    private fun displayName(uri: Uri): String =
        contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) ?: "selected file" else "selected file"
        } ?: "selected file"

    private fun inspect() {
        val uri = nspUri
        if (uri == null) { report.text = "Select an NSP file first."; return }
        try {
            contentResolver.openInputStream(uri)?.use { report.text = Pfs0Inspector.inspect(it) }
                ?: run { report.text = "Unable to open file." }
        } catch (e: Exception) { report.text = "Inspection failed: ${e.message ?: e.javaClass.simpleName}" }
    }
}
