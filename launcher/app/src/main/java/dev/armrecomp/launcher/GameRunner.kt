package dev.armrecomp.launcher

import android.content.Context
import java.io.File
import java.util.concurrent.Executors

/** Runs the recompiled game once at a time on a background thread. [onDone] is called on that thread. */
object GameRunner {
    private val io = Executors.newSingleThreadExecutor()
    @Volatile var running = false
        private set
    @Volatile var lastResult = "not run yet"
        private set

    fun imageFile(ctx: Context) = File(ctx.getExternalFilesDir(null), "image.bin")

    fun start(ctx: Context, onDone: (String) -> Unit) {
        if (!NativeBridge.loaded) { onDone("Native library not loaded (arm64-v8a device required)."); return }
        val n = NativeBridge.functionCount()
        if (n == 0) { onDone("No recompiled functions are linked into this build. Run the recompiler on a PC, then tools/prepare_android.py --target launcher, then rebuild."); return }
        val image = imageFile(ctx)
        if (!image.exists()) { onDone("$n functions linked. image.bin not found. Copy it to:\n${image.absolutePath}"); return }
        if (running) { onDone("Already running."); return }
        running = true
        io.execute {
            val romfs = RomFsHelper.mountFromPrefs(ctx)   // file I/O: keep it off the UI thread
            val msg = try { NativeBridge.runGame(image.absolutePath, 0x08000000L) } catch (e: Throwable) { "failed: ${e.message}" }
            lastResult = msg
            running = false
            onDone("$n functions linked. $msg\n$romfs")
        }
    }
}
