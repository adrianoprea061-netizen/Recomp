package dev.armrecomp.launcher

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import java.io.FileOutputStream

class GraphicsSettingsActivity : Activity() {
    enum class Preset(val id: String, val title: String, val subtitle: String, val fps: Int, val scalePct: Int) {
        LIGHT("light", "Light", "30 fps · 960 × 540", 30, 75),
        BALANCED("balanced", "Balanced", "30 fps · game size (Recommended)", 30, 100),
        SMOOTH("smooth", "Smooth", "30 → 60 paced", 60, 85),
        FPS60("fps60", "60 fps", "60 fps · game size", 60, 100),
        CUSTOM("custom", "Custom", "Your own mix", 30, 100)
    }

    private lateinit var gpuBadge: TextView
    private lateinit var presetStatus: TextView
    private lateinit var driverStatus: TextView
    private lateinit var fpsValue: TextView
    private lateinit var resValue: TextView
    private lateinit var latencyValue: TextView

    private var currentPreset = Preset.BALANCED
    private var currentFps = 30
    private var currentResPct = 100
    private var currentLatency = "Balanced"

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        loadPrefs()
        buildUi()
    }

    private fun buildUi() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(24, 28, 24, 24)
            setBackgroundColor(0xFF0E1412.toInt())
        }
        fun heading(text: String, size: Float) = TextView(this).apply {
            this.text = text; textSize = size; setTextColor(0xFFF2F6F3.toInt())
            setPadding(0, 8, 0, 8)
        }
        fun body(text: String) = TextView(this).apply {
            this.text = text; textSize = 13f; setTextColor(0xFFA7B5AD.toInt())
            setPadding(0, 4, 0, 10); setTextIsSelectable(true)
        }

        root.addView(heading("Graphics & Driver Profile", 24f))
        val probeSummary = if (NativeBridge.loaded) NativeBridge.vulkanProbe() else "Native Vulkan probe unavailable."
        gpuBadge = body(probeSummary)
        root.addView(gpuBadge)

        root.addView(heading("1. Performance Preset", 18f))
        presetStatus = body("")
        root.addView(presetStatus)

        for (preset in Preset.values()) {
            root.addView(Button(this).apply {
                text = "${preset.title} — ${preset.subtitle}"
                isAllCaps = false
                setOnClickListener {
                    currentPreset = preset
                    if (preset != Preset.CUSTOM) {
                        currentFps = preset.fps
                        currentResPct = preset.scalePct
                    }
                    savePrefs()
                    refreshLabels()
                }
            }, fullWidth())
        }

        root.addView(heading("2. Tuning Options", 18f))
        fpsValue = body("")
        root.addView(fpsValue)
        root.addView(Button(this).apply {
            text = "Toggle Frame Rate (30 fps / 60 fps)"
            isAllCaps = false
            setOnClickListener {
                currentFps = if (currentFps == 30) 60 else 30
                currentPreset = Preset.CUSTOM
                savePrefs(); refreshLabels()
            }
        }, fullWidth())

        resValue = body("")
        root.addView(resValue)
        root.addView(Button(this).apply {
            text = "Cycle Render Resolution (75% · 100% Game Default · 125%)"
            isAllCaps = false
            setOnClickListener {
                currentResPct = when (currentResPct) {
                    75 -> 100
                    100 -> 125
                    else -> 75
                }
                currentPreset = Preset.CUSTOM
                savePrefs(); refreshLabels()
            }
        }, fullWidth())

        latencyValue = body("")
        root.addView(latencyValue)
        root.addView(Button(this).apply {
            text = "Cycle Latency Mode (Responsive · Balanced · Smoothest)"
            isAllCaps = false
            setOnClickListener {
                currentLatency = when (currentLatency) {
                    "Responsive" -> "Balanced"
                    "Balanced" -> "Smoothest"
                    else -> "Responsive"
                }
                currentPreset = Preset.CUSTOM
                savePrefs(); refreshLabels()
            }
        }, fullWidth())

        root.addView(heading("3. Custom Vulkan / Turnip Driver (.so)", 18f))
        driverStatus = body("")
        root.addView(driverStatus)
        root.addView(Button(this).apply {
            text = "Import Custom Mesa Turnip Vulkan Driver (.so)"
            isAllCaps = false
            setOnClickListener {
                val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                    addCategory(Intent.CATEGORY_OPENABLE)
                    type = "*/*"
                }
                startActivityForResult(i, REQ_DRIVER)
            }
        }, fullWidth())

        root.addView(Button(this).apply {
            text = "Start Game"
            isAllCaps = false
            setOnClickListener {
                GameRunner.start(this@GraphicsSettingsActivity) { msg ->
                    runOnUiThread { presetStatus.text = msg }
                }
            }
        }, fullWidth())

        refreshLabels()
        setContentView(ScrollView(this).apply { addView(root) })
    }

    @Deprecated("Legacy document picker callback")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_DRIVER && resultCode == RESULT_OK) {
            val uri: Uri = data?.data ?: return
            val dir = File(filesDir, "vulkan-driver").apply { mkdirs() }
            val out = File(dir, "libvulkan_custom.so")
            contentResolver.openInputStream(uri)?.use { input ->
                FileOutputStream(out).use { output -> input.copyTo(output) }
            }
            getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
                .putString(KEY_DRIVER_PATH, out.absolutePath)
                .apply()
            refreshLabels()
        }
    }

    private fun loadPrefs() {
        val p = getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val id = p.getString(KEY_PRESET, Preset.BALANCED.id)
        currentPreset = Preset.values().firstOrNull { it.id == id } ?: Preset.BALANCED
        currentFps = p.getInt(KEY_FPS, 30)
        currentResPct = p.getInt(KEY_RES_PCT, 100)
        currentLatency = p.getString(KEY_LATENCY, "Balanced") ?: "Balanced"
    }

    private fun savePrefs() {
        getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY_PRESET, currentPreset.id)
            .putInt(KEY_FPS, currentFps)
            .putInt(KEY_RES_PCT, currentResPct)
            .putString(KEY_LATENCY, currentLatency)
            .apply()
    }

    private fun refreshLabels() {
        presetStatus.text = "Active profile: ${currentPreset.title} (${currentPreset.subtitle})"
        fpsValue.text = "Frame rate: $currentFps fps"
        resValue.text = "Render resolution: ${if (currentResPct == 100) "Game default (100%)" else "$currentResPct%"}"
        latencyValue.text = "Latency: $currentLatency"
        val customDriver = getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(KEY_DRIVER_PATH, null)
        driverStatus.text = if (customDriver != null && File(customDriver).isFile) {
            "Custom Vulkan driver staged: $customDriver"
        } else {
            "Driver: System Vulkan / Adreno Turnip recommended (Adreno GPUs require external memory host / dma-buf extensions)."
        }
    }

    private fun fullWidth() = LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT
    )

    companion object {
        private const val PREFS = "armrecomp_graphics_prefs"
        private const val KEY_PRESET = "preset"
        private const val KEY_FPS = "fps"
        private const val KEY_RES_PCT = "res_pct"
        private const val KEY_LATENCY = "latency"
        private const val KEY_DRIVER_PATH = "custom_vulkan_driver"
        private const val REQ_DRIVER = 602
    }
}

