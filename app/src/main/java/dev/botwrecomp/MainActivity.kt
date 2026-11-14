package dev.botwrecomp

import android.app.Activity
import android.os.Bundle
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import kotlin.concurrent.thread

class MainActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val dir = getExternalFilesDir(null)!!
        val image = File(dir, "image.bin")
        val log = TextView(this).apply {
            setPadding(24, 24, 24, 24)
            text = "Recompiled functions linked in: ${NativeBridge.functionCount()}\n\n" +
                "Copy your own image.bin (made by botw_recomp on a PC) to:\n${image.absolutePath}\n\n" +
                "adb push image.bin ${image.absolutePath}\n"
        }
        val run = Button(this).apply {
            text = "Run recompiled main"
            setOnClickListener {
                isEnabled = false
                thread {
                    val msg = if (!image.exists()) "image.bin not found" else NativeBridge.run(image.absolutePath, 0x08000000L)
                    runOnUiThread { log.append("\n$msg\n"); isEnabled = true }
                }
            }
        }
        setContentView(LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            addView(run, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)
            addView(ScrollView(this@MainActivity).apply { addView(log) })
        })
    }
}
