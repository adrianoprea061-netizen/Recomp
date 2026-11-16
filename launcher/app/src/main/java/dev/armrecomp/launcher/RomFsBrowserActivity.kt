package dev.armrecomp.launcher

import android.app.Activity
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.util.Locale

/** Read-only browser for the already-mounted, already-plain RomFS. */
class RomFsBrowserActivity : Activity() {
    private val bg = 0xFF0C120F.toInt()
    private val gold = 0xFFE3B65C.toInt()
    private val cText = 0xFFE6EDE8.toInt()
    private val muted = 0xFF8A9A90.toInt()
    private val green = 0xFF4FD6A0.toInt()
    private var path = ""
    private var viewingFile = false
    private lateinit var location: TextView
    private lateinit var content: LinearLayout
    private lateinit var status: TextView

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(bg); setPadding(dp(16), dp(12), dp(16), dp(16)) }
        val header = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
        header.addView(TextView(this).apply { this.text = "RomFS Browser"; textSize = 23f; setTextColor(gold) }, LinearLayout.LayoutParams(0, -2, 1f))
        header.addView(Button(this).apply { this.text = "Close"; setOnClickListener { finish() } })
        root.addView(header)
        location = TextView(this).apply { textSize = 12f; setTextColor(muted); setPadding(0, dp(10), 0, dp(8)) }
        root.addView(location)
        val actions = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        actions.addView(Button(this).apply { this.text = "Up"; setOnClickListener { goUp() } })
        actions.addView(Button(this).apply { this.text = "Refresh"; setOnClickListener { renderDirectory() } })
        root.addView(actions)
        status = TextView(this).apply { textSize = 12f; setTextColor(green); setPadding(0, dp(6), 0, dp(6)) }
        root.addView(status)
        val scroll = ScrollView(this)
        content = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(content)
        root.addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))
        setContentView(root)

        if (!NativeBridge.loaded) {
            status.text = "Native engine unavailable. This build requires arm64-v8a."
            return
        }
        val mount = RomFsHelper.mountFromPrefs(this)
        status.text = mount
        if (mount.contains("mounted")) renderDirectory()
    }

    private fun goUp() {
        if (viewingFile) { viewingFile = false; renderDirectory(); return }
        if (path.isEmpty()) return
        path = path.substringBeforeLast('/', "")
        renderDirectory()
    }

    private fun renderDirectory() {
        if (!NativeBridge.loaded) return
        viewingFile = false
        location.text = "/${path}".trimEnd('/').ifEmpty { "/" }
        content.removeAllViews()
        val listing = NativeBridge.romFsList(path)
        if (listing.isBlank()) {
            addMessage("This folder is empty, unavailable, or not mounted.")
            return
        }
        val entries = listing.lineSequence().filter { it.isNotBlank() }.toList().sortedWith(compareBy<String>({ !it.endsWith("/") }, { it.lowercase(Locale.ROOT) }))
        status.text = "${entries.size} entries · read-only"
        for (entry in entries) {
            val isDir = entry.endsWith("/")
            val name = if (isDir) entry.dropLast(1) else entry
            val row = TextView(this).apply {
                this.text = (if (isDir) "📁  " else "📄  ") + name
                textSize = 15f
                setTextColor(if (isDir) green else cText)
                setPadding(dp(12), dp(13), dp(8), dp(13))
                isClickable = true
                setOnClickListener {
                    val child = if (path.isEmpty()) name else "$path/$name"
                    if (isDir) { path = child; renderDirectory() } else showFile(child)
                }
            }
            content.addView(row, LinearLayout.LayoutParams(-1, -2))
            content.addView(View(this).apply { setBackgroundColor(0xFF26332B.toInt()) }, LinearLayout.LayoutParams(-1, dp(1)))
        }
    }

    private fun showFile(filePath: String) {
        viewingFile = true
        location.text = "/$filePath"
        val meta = NativeBridge.romFsStat(filePath)
        val preview = NativeBridge.romFsRead(filePath, 0L, 64)
        content.removeAllViews()
        addMessage("FILE\n$filePath\n\n$meta\n\nFirst 64 bytes (hex + ASCII):\n$preview\n\nPreview only. The file is not modified or extracted.")
        status.text = "File metadata and read-only preview"
    }

    private fun addMessage(message: String) {
        content.addView(TextView(this).apply {
            text = message
            textSize = 13f
            setTextColor(cText)
            setPadding(dp(10), dp(14), dp(10), dp(14))
            setTextIsSelectable(true)
        }, ViewGroup.LayoutParams(-1, -2))
    }
}
