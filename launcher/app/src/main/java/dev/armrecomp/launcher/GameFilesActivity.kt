package dev.armrecomp.launcher

import android.app.Activity
import android.content.Intent
import android.content.SharedPreferences
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.os.StatFs
import android.os.SystemClock
import android.provider.DocumentsContract
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.util.Locale
import java.util.concurrent.Executors

/**
 * "Game Files" screen: pick the folder with your own, already-extracted game files, choose between using them in place
 * or copying them into the app, and run a scan that recognises them by their plain headers. Nothing is ever decrypted.
 */
class GameFilesActivity : Activity() {
    private class Row(val key: String, val title: String, val selector: Boolean) {
        var view: LinearLayout? = null
        var titleView: TextView? = null
        var valueView: TextView? = null
        var enabled = true
    }

    private val cBg = 0xFF0C120F.toInt(); private val cGold = 0xFFE3B65C.toInt(); private val cGoldDim = 0xFFB59248.toInt()
    private val cGreen = 0xFF4FD6A0.toInt(); private val cText = 0xFFE6EDE8.toInt(); private val cMuted = 0xFF8A9A90.toInt()
    private val cDim = 0xFF55645B.toInt(); private val cLine = 0xFF3A3220.toInt(); private val cSel = 0xFF12301F.toInt()

    private val rows = listOf(Row("version", "Version", false), Row("mode", "Game files", true),
        Row("folder", "Game files folder", false), Row("setup", "Set up game files", false))
    private lateinit var prefs: SharedPreferences
    private lateinit var helpTitle: TextView
    private lateinit var helpBody: TextView
    private lateinit var statusText: TextView
    private lateinit var resultText: TextView
    private val io = Executors.newSingleThreadExecutor()

    private var mode = 0                // 0 = use in place, 1 = copy
    private var treeUri: Uri? = null
    private var selectedKey = "mode"
    private var lastSummary = ""
    private var lastBuild: String? = null
    private var lastBytes = 0L
    @Volatile private var busy = false
    @Volatile private var cancel = false

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("gamefiles", MODE_PRIVATE)
        mode = prefs.getInt("mode", 0)
        prefs.getString("tree", null)?.let { s ->
            val u = Uri.parse(s)
            if (contentResolver.persistedUriPermissions.any { it.uri == u && it.isReadPermission }) treeUri = u
        }
        lastSummary = prefs.getString("summary", "") ?: ""
        lastBuild = prefs.getString("build", null)
        lastBytes = prefs.getLong("bytes", 0L)
        buildUi()
        refreshAll()
    }

    override fun onDestroy() { cancel = true; super.onDestroy() }

    // ---- UI ---------------------------------------------------------------------------------------
    private fun buildUi() {
        val wide = resources.configuration.screenWidthDp >= 700
        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(cBg) }
        val bar = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; setPadding(dp(20), dp(14), dp(10), dp(6)) }
        bar.addView(TextView(this).apply { text = "Game Files"; textSize = 26f; setTextColor(cGold) }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        bar.addView(TextView(this).apply { text = "\u2715"; textSize = 22f; setTextColor(cText); setPadding(dp(14), dp(6), dp(14), dp(6)); setOnClickListener { finish() } })
        root.addView(bar)

        val left = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(dp(14), 0, dp(14), dp(20)) }
        left.addView(section("GAME VERSION"))
        left.addView(rowView(rows[0]))
        left.addView(section("YOUR COPY OF THE GAME"))
        left.addView(rowView(rows[1]))
        left.addView(rowView(rows[2]))
        left.addView(section("SET UP"))
        left.addView(rowView(rows[3]))
        statusText = TextView(this).apply { textSize = 12.5f; setTextColor(cGreen); setPadding(dp(8), dp(10), dp(8), 0) }
        left.addView(statusText)
        val browseButton = TextView(this).apply {
            text = "  Browse mounted RomFS  ›"
            textSize = 15f
            setTextColor(cGreen)
            setPadding(dp(12), dp(14), dp(12), dp(14))
            isClickable = true
            setOnClickListener {
                if (!NativeBridge.loaded) {
                    Toast.makeText(this@GameFilesActivity, "Native library is not available on this device.", Toast.LENGTH_LONG).show()
                } else {
                    startActivity(Intent(this@GameFilesActivity, RomFsBrowserActivity::class.java))
                }
            }
        }
        left.addView(browseButton)
        left.addView(section("DETECTED"))
        resultText = TextView(this).apply { textSize = 12f; setTextColor(cText); typeface = Typeface.MONOSPACE; setPadding(dp(8), dp(4), dp(8), dp(4)); setTextIsSelectable(true) }
        left.addView(resultText)

        val right = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(dp(18), dp(14), dp(18), dp(24)) }
        helpTitle = TextView(this).apply { textSize = 15f; setTextColor(cGold); letterSpacing = 0.05f }
        right.addView(helpTitle)
        right.addView(View(this).apply { setBackgroundColor(cLine) }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1)).apply { topMargin = dp(8); bottomMargin = dp(10) })
        helpBody = TextView(this).apply { textSize = 14f; setTextColor(cText); setLineSpacing(0f, 1.25f) }
        right.addView(helpBody)

        val body = LinearLayout(this).apply { orientation = if (wide) LinearLayout.HORIZONTAL else LinearLayout.VERTICAL }
        if (wide) {
            body.addView(left, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.3f))
            body.addView(View(this).apply { setBackgroundColor(cLine) }, LinearLayout.LayoutParams(dp(1), ViewGroup.LayoutParams.MATCH_PARENT))
            body.addView(right, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        } else {
            body.addView(left, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
            body.addView(View(this).apply { setBackgroundColor(cLine) }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1)))
            body.addView(right, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        }
        root.addView(ScrollView(this).apply { addView(body) }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
        setContentView(root)
    }

    private fun section(title: String): View {
        val l = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; setPadding(dp(8), dp(16), dp(8), dp(4)) }
        l.addView(TextView(this).apply { text = title; textSize = 11.5f; setTextColor(cGoldDim); letterSpacing = 0.08f; setPadding(0, 0, dp(10), 0) })
        l.addView(View(this).apply { setBackgroundColor(cLine) }, LinearLayout.LayoutParams(0, dp(1), 1f))
        return l
    }

    private fun arrow(s: String, onClick: () -> Unit) = TextView(this).apply {
        text = s; textSize = 16f; setTextColor(cGreen); setPadding(dp(10), dp(6), dp(10), dp(6)); setOnClickListener { onClick() }
    }

    private fun rowView(r: Row): View {
        val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; setPadding(dp(14), dp(15), dp(10), dp(15)); isClickable = true }
        val title = TextView(this).apply { text = r.title; textSize = 16f }
        row.addView(title, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        if (r.selector) row.addView(arrow("\u25C0") { if (!busy) cycle() })
        val value = TextView(this).apply { textSize = 15f; gravity = Gravity.END; setPadding(dp(8), 0, dp(8), 0) }
        row.addView(value)
        if (r.selector) row.addView(arrow("\u25B6") { if (!busy) cycle() })
        else row.addView(TextView(this).apply { text = "\u203A"; textSize = 22f; setTextColor(cGreen); setPadding(dp(4), 0, dp(6), 0) })
        row.setOnClickListener { onRowTap(r) }
        r.view = row; r.titleView = title; r.valueView = value
        val holder = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        holder.addView(row, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { topMargin = dp(4); bottomMargin = dp(4) })
        return holder
    }

    private fun folderLabel(u: Uri): String = try {
        DocumentsContract.getTreeDocumentId(u).substringAfter(':').ifEmpty { "storage root" }
    } catch (e: Exception) { "selected folder" }

    private fun refreshAll() {
        rows[0].valueView!!.text = lastBuild?.let { "build " + it.take(16) } ?: "not detected"
        rows[1].valueView!!.text = if (mode == 0) "Use them in place" else "Copy them"
        rows[2].valueView!!.text = treeUri?.let { folderLabel(it) } ?: "Choose\u2026"
        rows[3].valueView!!.text = if (busy) "Cancel" else ""
        rows[0].enabled = true
        rows[1].enabled = !busy
        rows[2].enabled = !busy
        rows[3].enabled = busy || treeUri != null
        resultText.text = if (lastSummary.isEmpty()) "Nothing scanned yet." else lastSummary
        styleRows()
        showHelp()
    }

    private fun styleRows() {
        for (r in rows) {
            val sel = r.key == selectedKey
            r.view!!.background = if (sel) GradientDrawable().apply { setColor(cSel); cornerRadius = dp(8).toFloat(); setStroke(dp(2), cGreen) } else null
            r.titleView!!.setTextColor(if (r.enabled) cText else cDim)
            r.valueView!!.setTextColor(if (r.enabled) cText else cDim)
        }
    }

    private fun showHelp() {
        val priv = "\n\nThis app only reads plain files. It never decrypts anything: encrypted .nca files are listed but not opened. Use your own already-extracted ExeFS / RomFS files."
        when (selectedKey) {
            "version" -> { helpTitle.text = "GAME VERSION"; helpBody.text = "Shown after Set up. The build ID is read from the plain header of the game's main executable (NSO). No version table is bundled, so this is the raw build ID." }
            "mode" -> {
                helpTitle.text = "GAME FILES"
                val need = if (lastBytes > 0) "about ${GameScan.gb(lastBytes)}" else "the size of the folder (known after Set up)"
                helpBody.text = "Use them in place: the app reads your files directly from the folder you chose, through Android's folder permission (no all-files access needed). Nothing is copied, so it saves the space and the wait. The folder must stay where it is: if it is moved or deleted, choose it again.\n\n" +
                    "Copy them: Set up copies every file from your folder into this app's own storage ($need). Your folder can be moved or deleted afterwards."
            }
            "folder" -> { helpTitle.text = "GAME FILES FOLDER"; helpBody.text = "Choose the folder that holds your already-extracted game files (ExeFS and RomFS), or your NSP. The choice is remembered." + priv }
            else -> { helpTitle.text = "SET UP"; helpBody.text = "Scans the chosen folder and recognises files by their plain headers: executables (NSO), program metadata (NPDM), NSP / XCI containers, RomFS folders. In Copy mode the files are then copied into the app." + priv }
        }
    }

    private fun selectRow(key: String) { selectedKey = key; styleRows(); showHelp() }

    private fun onRowTap(r: Row) {
        selectRow(r.key)
        when (r.key) {
            "mode" -> if (!busy) cycle()
            "folder" -> if (!busy) pickFolder()
            "setup" -> startSetup()
        }
    }

    private fun cycle() {
        mode = 1 - mode
        prefs.edit().putInt("mode", mode).apply()
        refreshAll()
    }

    // ---- folder picking -----------------------------------------------------------------------------
    private fun pickFolder() {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).addFlags(
            Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or Intent.FLAG_GRANT_PREFIX_URI_PERMISSION)
        try { startActivityForResult(i, 21) } catch (e: Exception) { Toast.makeText(this, "No folder picker available on this device.", Toast.LENGTH_LONG).show() }
    }

    @Deprecated("kept for the platform Activity API")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != 21 || resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        try { contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        catch (e: SecurityException) { Toast.makeText(this, "Could not keep access to that folder: ${e.message}", Toast.LENGTH_LONG).show(); return }
        treeUri = uri
        lastSummary = ""; lastBuild = null; lastBytes = 0L
        prefs.edit().putString("tree", uri.toString()).remove("summary").remove("build").remove("bytes").apply()
        statusText.text = ""
        refreshAll()
    }

    // ---- scan (and optional copy) ---------------------------------------------------------------------
    private fun postStatus(s: String) = runOnUiThread { statusText.text = s }

    private fun startSetup() {
        if (busy) { cancel = true; postStatus("Cancelling..."); return }
        val uri = treeUri ?: run { Toast.makeText(this, "Choose a game files folder first.", Toast.LENGTH_SHORT).show(); return }
        if (!NativeBridge.loaded) { statusText.text = "Native library not loaded (arm64-v8a device required)."; return }
        busy = true; cancel = false
        statusText.text = "Scanning..."
        refreshAll()
        val copyMode = mode == 1
        io.execute {
            var msg: String
            var result: GameScan.Result? = null
            try {
                result = GameScan.scan(this, uri, { cancel }) { postStatus(it) }
                msg = if (result.cancelled) "Cancelled." else "Scan finished."
                if (copyMode && !cancel) msg = copyFiles(result)
                if (!result.cancelled && !cancel) {
                    val romfsValidation = rememberRomFs(result, copyMode)
                    msg += "\n" + romfsValidation + "\n" + RomFsHelper.mountFromPrefs(this)
                }
            } catch (e: Exception) { msg = "Failed: ${e.message ?: e.javaClass.simpleName}" }
            val r = result
            runOnUiThread {
                busy = false
                if (r != null) {
                    lastSummary = r.summary(); lastBuild = r.buildId(); lastBytes = r.totalBytes
                    prefs.edit().putString("summary", lastSummary).putString("build", lastBuild).putLong("bytes", lastBytes).apply()
                }
                statusText.text = msg
                refreshAll()
            }
        }
    }

    /** Remembers RomFS, validates image metadata, and saves the values MainActivity uses for launch checks. */
    private fun rememberRomFs(r: GameScan.Result, copied: Boolean): String {
        val build = r.buildId()
        val hasNso = r.of("nso").isNotEmpty()
        val ed = prefs.edit()
            .remove("romfs_file")
            .remove("romfs_uri")
            .remove("romfs_dir")
            .putString("base_build_id", build)
        val image = r.of("romfs").firstOrNull()
        val base = File(getExternalFilesDir(null) ?: filesDir, "game")
        var romfsValidated = false
        var validationReport = "RomFS inspection: no plain RomFS image found."

        if (image != null) {
            val staged = File(base, image.rel)
            val fileEntry = r.files.firstOrNull { it.rel == image.rel }
            val fd = if (copied && staged.isFile) {
                ed.putString("romfs_file", staged.absolutePath)
                ParcelFileDescriptor.open(staged, ParcelFileDescriptor.MODE_READ_ONLY).detachFd()
            } else {
                if (fileEntry != null) ed.putString("romfs_uri", fileEntry.uri.toString())
                fileEntry?.let { contentResolver.openFileDescriptor(it.uri, "r")?.detachFd() }
            }
            if (fd != null) {
                validationReport = try {
                    NativeBridge.inspectRomFs(fd)
                } catch (e: Exception) {
                    "RomFS inspection failed: ${e.message ?: e.javaClass.simpleName}"
                }
                romfsValidated = validationReport.startsWith("RomFS valid:")
            } else {
                validationReport = "RomFS inspection failed: could not open the selected image."
            }
        } else if (copied) {
            val dir = r.files.map { it.rel }.firstOrNull { ("/" + it.lowercase()).contains("/romfs/") }
                ?.let { rel -> val i = rel.lowercase().indexOf("romfs/"); rel.substring(0, i + 5) }
            val stagedDir = dir?.let { File(base, it) }
            if (stagedDir != null && stagedDir.isDirectory) {
                ed.putString("romfs_dir", stagedDir.absolutePath)
                romfsValidated = true
                validationReport = "Extracted RomFS directory staged: ${stagedDir.absolutePath}"
            } else if (dir != null) {
                validationReport = "Extracted RomFS folder detected, but it is not staged for native access. Use Copy mode."
            }
        }

        ed.putString("romfs_validation", validationReport)
            .putBoolean("route2_validated", hasNso && romfsValidated)
            .apply()
        return validationReport
    }

    /** Copies every scanned file into <app files>/game, keeping the relative layout. Resumes: same-size files are skipped. */
    private fun copyFiles(result: GameScan.Result): String {
        val base = File(getExternalFilesDir(null) ?: filesDir, "game")
        base.mkdirs()
        val need = result.totalBytes
        val free = StatFs(base.path).availableBytes
        if (free < need + 256L * 1048576) return "Not enough free space: need ${GameScan.gb(need)} (+256 MB margin), have ${GameScan.gb(free)}."
        val baseCanon = base.canonicalPath + File.separator
        val buf = ByteArray(1 shl 20)
        var done = 0L
        var lastPost = 0L
        for (f in result.files) {
            if (cancel) return "Copy cancelled after ${GameScan.gb(done)}."
            val dest = File(base, f.rel)
            if (!dest.canonicalPath.startsWith(baseCanon)) continue          // never write outside the app folder
            if (dest.exists() && dest.length() == f.size) { done += f.size; continue }
            dest.parentFile?.mkdirs()
            val input = contentResolver.openInputStream(f.uri) ?: continue
            input.use { ins ->
                dest.outputStream().use { outs ->
                    while (true) {
                        val n = ins.read(buf)
                        if (n <= 0) break
                        outs.write(buf, 0, n)
                        done += n
                        val now = SystemClock.uptimeMillis()
                        if (now - lastPost > 300) { lastPost = now; postStatus("Copying ${GameScan.gb(done)} / ${GameScan.gb(need)}"); if (cancel) break }
                    }
                }
            }
        }
        prefs.edit().putString("copied", base.absolutePath).apply()
        return "Copied ${GameScan.gb(done)} to ${base.absolutePath}"
    }
}
