package dev.armrecomp.launcher

import android.app.Activity
import android.app.ActivityManager
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.DisplayMetrics
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import org.json.JSONObject
import java.io.File
import java.util.Locale

/** Boot-time diagnostics: device RAM, GPU/Vulkan info, a live surface test, the guest memory map and HLE/SVC state. */
class DiagnosticsActivity : Activity() {
    private val ui = Handler(Looper.getMainLooper())
    private lateinit var deviceText: TextView
    private lateinit var gpuText: TextView
    private lateinit var runtimeText: TextView
    private lateinit var mapView: GuestMapView
    private lateinit var legendText: TextView
    private lateinit var gfx: GfxTestView
    private lateinit var gfxButton: Button
    private lateinit var runButton: Button
    private var vulkanReport: String? = null

    private val tick = object : Runnable {
        override fun run() { refresh(); ui.postDelayed(this, 1000) }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val d = resources.displayMetrics.density
        val panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((14 * d).toInt(), (16 * d).toInt(), (14 * d).toInt(), (16 * d).toInt())
            setBackgroundColor(0xFF111722.toInt())
        }
        fun heading(s: String) = TextView(this).apply { text = s; textSize = 18f; setTextColor(Color.WHITE); setPadding(0, (14 * d).toInt(), 0, (6 * d).toInt()) }
        fun body() = TextView(this).apply { textSize = 12.5f; setTextColor(0xFFE0E7F0.toInt()); typeface = android.graphics.Typeface.MONOSPACE; setTextIsSelectable(true) }
        fun note(s: String) = TextView(this).apply { text = s; textSize = 11.5f; setTextColor(0xFF8FA3BC.toInt()) }
        val full = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)

        panel.addView(TextView(this).apply { text = "Diagnostics & graphics test"; textSize = 23f; setTextColor(Color.WHITE) })
        panel.addView(note("Refreshes every second. Nothing here reads game data or keys."))

        panel.addView(heading("Device and memory"))
        deviceText = body(); panel.addView(deviceText)

        panel.addView(heading("Graphics"))
        gpuText = body(); panel.addView(gpuText)
        panel.addView(Button(this).apply {
            text = "Probe Vulkan devices"; isAllCaps = false
            setOnClickListener {
                text = "Probing..."
                Thread {
                    val r = try { if (NativeBridge.loaded) NativeBridge.vulkanProbe() else "Native library not loaded." } catch (e: Throwable) { "probe failed: ${e.message}" }
                    runOnUiThread { vulkanReport = r; text = "Probe Vulkan devices"; refresh() }
                }.start()
            }
        }, full)
        gfx = GfxTestView(this)
        panel.addView(gfx, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (230 * d).toInt()).apply { topMargin = (8 * d).toInt() })
        gfxButton = Button(this).apply {
            text = "Start surface test"; isAllCaps = false
            setOnClickListener { if (gfx.isRunning()) { gfx.stopTest(); text = "Start surface test" } else { gfx.startTest(); text = "Stop surface test" } }
        }
        panel.addView(gfxButton, full)
        panel.addView(note("Surface test = Canvas drawing to a SurfaceView: checks the window, compositor and frame pacing. The Vulkan probe lists devices and memory heaps. A Vulkan render test is not implemented yet."))

        panel.addView(heading("Guest memory map (4 GiB space)"))
        mapView = GuestMapView(this)
        panel.addView(mapView, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (46 * d).toInt()))
        legendText = body(); panel.addView(legendText)

        panel.addView(heading("Recompiled runtime / HLE"))
        runButton = Button(this).apply {
            text = "Run recompiled game (image.bin)"; isAllCaps = false
            setOnClickListener {
                GameRunner.start(this@DiagnosticsActivity) { msg -> runOnUiThread { lastRunMessage = msg; refresh() } }
                refresh()
            }
        }
        panel.addView(runButton, full)
        runtimeText = body(); panel.addView(runtimeText)

        setContentView(ScrollView(this).apply { addView(panel) })
    }

    @Volatile private var lastRunMessage: String = GameRunner.lastResult

    override fun onResume() { super.onResume(); ui.post(tick) }
    override fun onPause() { super.onPause(); ui.removeCallbacks(tick); gfx.stopTest(); gfxButton.text = "Start surface test" }

    private fun mb(b: Long) = String.format(Locale.US, "%.0f MB", b / 1048576.0)

    private fun procStatus(): Map<String, String> {
        val m = HashMap<String, String>()
        try { File("/proc/self/status").forEachLine { l -> val i = l.indexOf(':'); if (i > 0) m[l.substring(0, i)] = l.substring(i + 1).trim() } } catch (_: Exception) {}
        return m
    }

    @Suppress("DEPRECATION")
    private fun refresh() {
        val am = getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        val mi = ActivityManager.MemoryInfo(); am.getMemoryInfo(mi)
        val ps = procStatus()
        val sb = StringBuilder()
        sb.appendLine("${Build.MANUFACTURER} ${Build.MODEL}")
        sb.appendLine("Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT}), ABIs: ${Build.SUPPORTED_ABIS.joinToString()}")
        sb.appendLine("CPU cores: ${Runtime.getRuntime().availableProcessors()}")
        sb.appendLine("Device RAM: ${mb(mi.totalMem)} total, ${mb(mi.availMem)} free" + if (mi.lowMemory) "  LOW MEMORY" else "")
        sb.appendLine("App heap limit: ${am.memoryClass} MB (large ${am.largeMemoryClass} MB)")
        sb.appendLine("Process RSS: ${ps["VmRSS"] ?: "?"}   threads: ${ps["Threads"] ?: "?"}")
        sb.append("Process VmSize: ${ps["VmSize"] ?: "?"}  (includes the 4 GiB guest reservation once a game has run; that is address space, not RAM)")
        deviceText.text = sb.toString()

        val g = StringBuilder()
        g.appendLine("OpenGL ES: ${am.deviceConfigurationInfo.glEsVersion}")
        val feats = packageManager.systemAvailableFeatures
        val vkv = feats.firstOrNull { it.name == "android.hardware.vulkan.version" }?.version
        val vkl = feats.firstOrNull { it.name == "android.hardware.vulkan.level" }?.version
        g.appendLine(if (vkv != null) "Vulkan (system feature): ${vkv shr 22}.${(vkv shr 12) and 0x3FF}, level ${vkl ?: "?"}" else "Vulkan: not reported by the system")
        val dm = DisplayMetrics(); windowManager.defaultDisplay.getRealMetrics(dm)
        g.appendLine("Display: ${dm.widthPixels}x${dm.heightPixels} @ ${dm.densityDpi} dpi, ${String.format(Locale.US, "%.1f", windowManager.defaultDisplay.refreshRate)} Hz")
        g.append("Surface test: ${gfx.status()}")
        vulkanReport?.let { g.append("\n\n").append(it) }
        gpuText.text = g.toString()

        if (!NativeBridge.loaded) { runtimeText.text = "Native library not loaded (arm64-v8a device required)."; return }
        try {
            val j = JSONObject(NativeBridge.diagnostics())
            val regions = j.getJSONArray("regions")
            val list = ArrayList<GuestMapView.Region>()
            val lg = StringBuilder()
            for (i in 0 until regions.length()) {
                val r = regions.getJSONObject(i)
                val perm = r.getInt("perm")
                val reg = GuestMapView.Region(r.getString("name"), r.getLong("start"), r.getLong("size"), perm)
                list.add(reg)
                lg.appendLine(String.format(Locale.US, "%-13s %08x-%08x %6s  %s", reg.name, reg.start, reg.start + reg.size, mb(reg.size),
                    (if (perm and 1 != 0) "r" else "-") + (if (perm and 2 != 0) "w" else "-") + (if (perm and 4 != 0) "x" else "-")))
            }
            mapView.setRegions(list)
            legendText.text = if (list.isEmpty()) "No guest regions yet (they appear when a game starts)." else lg.toString().trimEnd()

            val rs = StringBuilder()
            rs.appendLine("Recompiled functions linked: ${j.getInt("functions")}")
            rs.appendLine("Guest space reserved: ${mb(j.getLong("guest_reserved"))}   heap: ${mb(j.getLong("heap_size"))}")
            rs.appendLine("Run: ${if (GameRunner.running) "RUNNING" else "idle"}   last result: $lastRunMessage")
            val svc = j.getJSONArray("svc")
            if (svc.length() == 0) rs.appendLine("SVC calls: none yet")
            else { rs.appendLine("SVC calls:"); for (i in 0 until svc.length()) { val s = svc.getJSONObject(i); rs.appendLine(String.format(Locale.US, "  0x%02x %-26s x%d", s.getInt("num"), s.getString("name"), s.getLong("count"))) } }
            val th = j.optJSONObject("threads")
            if (th != null) rs.appendLine("Guest threads: created ${th.getLong("created")}, started ${th.getLong("started")}, alive ${th.getLong("alive")}   handles open: ${j.optLong("handles")}")
            val rf = j.optJSONObject("romfs")
            if (rf != null) {
                if (rf.optBoolean("mounted")) {
                    rs.appendLine("RomFS: ${rf.optString("kind")}, ${rf.optLong("files")} files, ${rf.optLong("reads")} reads (${rf.optLong("bytes")} bytes), ${rf.optLong("misses_total")} lookups missed")
                    val miss = rf.optJSONArray("misses")
                    if (miss != null && miss.length() > 0) { rs.appendLine("  recent misses (paths the game asked for that are not in the RomFS):"); for (i in 0 until miss.length()) rs.appendLine("    " + miss.getString(i)) }
                } else rs.appendLine("RomFS: not mounted")
            }
            val ipc = j.optJSONArray("ipc")
            if (ipc != null && ipc.length() > 0) { rs.appendLine("IPC / services (what the game asked for):"); for (i in 0 until ipc.length()) rs.appendLine("  " + ipc.getString(i)) }
            val err = j.getString("last_error"); if (err.isNotEmpty()) rs.appendLine("Last error: $err")
            val dbg = j.getString("debug_output"); if (dbg.isNotEmpty()) rs.appendLine("Guest debug output: $dbg")
            runtimeText.text = rs.toString().trimEnd()
        } catch (e: Exception) { runtimeText.text = "diagnostics unavailable: ${e.message}" }
    }
}

/** 4 GiB address-space bar with one coloured block per registered guest region. */
class GuestMapView(ctx: Context) : View(ctx) {
    data class Region(val name: String, val start: Long, val size: Long, val perm: Int)
    private var regions: List<Region> = emptyList()
    private val p = Paint(Paint.ANTI_ALIAS_FLAG)
    private val colors = intArrayOf(0xFF4FC3F7.toInt(), 0xFF81C784.toInt(), 0xFFFFB74D.toInt(), 0xFFBA68C8.toInt(), 0xFFE57373.toInt(), 0xFFFFF176.toInt())
    fun setRegions(r: List<Region>) { regions = r; invalidate() }
    override fun onDraw(c: Canvas) {
        val w = width.toFloat(); val h = height.toFloat(); val total = 4294967296.0
        val bar = h * 0.62f
        p.style = Paint.Style.FILL; p.color = 0xFF222B3A.toInt(); c.drawRect(0f, 0f, w, bar, p)
        regions.forEachIndexed { i, r ->
            val x0 = (r.start / total * w).toFloat()
            val x1 = maxOf(x0 + 3f, ((r.start + r.size) / total * w).toFloat())
            p.color = colors[i % colors.size]; c.drawRect(x0, 0f, x1, bar, p)
        }
        p.color = 0xFF8FA3BC.toInt(); p.textSize = h * 0.26f; p.strokeWidth = 2f
        for (g in 0..4) {
            val x = (g / 4f * (w - 2f)) + 1f
            c.drawLine(x, 0f, x, bar + 4f, p)
            val label = if (g == 0) "0" else "${g} GiB"
            val tw = p.measureText(label)
            c.drawText(label, (x - tw / 2f).coerceIn(0f, w - tw), h - 2f, p)
        }
    }
}

/** Canvas animation on a SurfaceView: colour bars, a moving square, a rotating triangle and a live FPS read-out. */
class GfxTestView(ctx: Context) : SurfaceView(ctx), SurfaceHolder.Callback {
    @Volatile private var running = false
    @Volatile private var fps = 0.0
    @Volatile private var worstMs = 0.0
    private var thread: Thread? = null

    init { holder.addCallback(this) }
    fun isRunning() = running
    fun status() = if (running) String.format(Locale.US, "running, %.1f fps, worst frame %.1f ms", fps, worstMs) else "stopped"

    fun startTest() {
        if (running) return
        running = true
        thread = Thread { loop() }.also { it.start() }
    }
    fun stopTest() {
        running = false
        try { thread?.join(500) } catch (_: InterruptedException) {}
        thread = null
    }
    override fun surfaceCreated(h: SurfaceHolder) {}
    override fun surfaceChanged(h: SurfaceHolder, format: Int, w: Int, hh: Int) {}
    override fun surfaceDestroyed(h: SurfaceHolder) { stopTest() }

    private fun loop() {
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        val tri = Path()
        val t0 = System.nanoTime()
        var last = t0; var prev = t0; var frames = 0; var worst = 0L
        while (running) {
            val canvas = try { holder.lockCanvas() } catch (_: Exception) { null }
            if (canvas == null) { try { Thread.sleep(16) } catch (_: InterruptedException) {}; continue }
            try { drawFrame(canvas, paint, tri, (System.nanoTime() - t0) / 1e9f) }
            finally { try { holder.unlockCanvasAndPost(canvas) } catch (_: Exception) {} }
            val now = System.nanoTime()
            frames++; worst = maxOf(worst, now - prev); prev = now
            if (now - last >= 1_000_000_000L) { fps = frames * 1e9 / (now - last); worstMs = worst / 1e6; frames = 0; worst = 0; last = now }
        }
    }

    private fun drawFrame(c: Canvas, p: Paint, tri: Path, t: Float) {
        val w = c.width.toFloat(); val h = c.height.toFloat()
        c.drawColor(0xFF0B0F17.toInt())
        val bars = intArrayOf(Color.WHITE, Color.YELLOW, Color.CYAN, Color.GREEN, Color.MAGENTA, Color.RED, Color.BLUE, Color.BLACK)
        p.style = Paint.Style.FILL
        for (i in bars.indices) { p.color = bars[i]; c.drawRect(i * w / bars.size, 0f, (i + 1) * w / bars.size, h * 0.2f, p) }
        val sx = (w - h * 0.18f) * (0.5f + 0.5f * Math.sin(t * 2.0).toFloat())
        p.color = 0xFFFFB74D.toInt(); c.drawRect(sx, h * 0.25f, sx + h * 0.18f, h * 0.25f + h * 0.18f, p)
        c.save(); c.translate(w / 2f, h * 0.68f); c.rotate(t * 90f)
        tri.reset(); val r = h * 0.2f
        tri.moveTo(0f, -r); tri.lineTo(r * 0.87f, r * 0.5f); tri.lineTo(-r * 0.87f, r * 0.5f); tri.close()
        p.color = 0xFF4FC3F7.toInt(); c.drawPath(tri, p); c.restore()
        p.color = Color.WHITE; p.textSize = h * 0.07f
        c.drawText(String.format(Locale.US, "%dx%d  %.1f fps  worst %.1f ms", c.width, c.height, fps, worstMs), 8f, h - 10f, p)
    }
}
