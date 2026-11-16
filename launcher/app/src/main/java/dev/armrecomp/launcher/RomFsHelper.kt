package dev.armrecomp.launcher

import android.content.Context
import android.net.Uri
import java.io.File

/**
 * Mounts the user's RomFS for the native runtime, from whatever the Game Files screen remembered:
 *  - "romfs_file": a RomFS image copied into the app's storage
 *  - "romfs_uri":  a RomFS image used in place through the folder permission (Storage Access Framework)
 *  - "romfs_dir":  an extracted RomFS folder in the app's storage
 * Everything is read-only and plain; nothing is decrypted.
 */
object RomFsHelper {
    fun mountFromPrefs(ctx: Context): String {
        if (!NativeBridge.loaded) return "RomFS: native library not loaded."
        val prefs = ctx.getSharedPreferences("gamefiles", Context.MODE_PRIVATE)
        val file = prefs.getString("romfs_file", null)
        val uri = prefs.getString("romfs_uri", null)
        val dir = prefs.getString("romfs_dir", null)
        val status = try {
            when {
                file != null && File(file).isFile -> {
                    val fd = android.os.ParcelFileDescriptor.open(File(file), android.os.ParcelFileDescriptor.MODE_READ_ONLY).detachFd()
                    NativeBridge.mountRomFsImage(fd)
                }
                uri != null -> {
                    val fd = ctx.contentResolver.openFileDescriptor(Uri.parse(uri), "r")?.detachFd()
                    if (fd == null) "RomFS: could not open the remembered image (choose the folder again)." else NativeBridge.mountRomFsImage(fd)
                }
                dir != null && File(dir).isDirectory -> NativeBridge.mountRomFsDir(dir)
                else -> return "RomFS: none configured (run Set up in Game files with a folder that contains a RomFS image or a romfs folder)."
            }
        } catch (e: Exception) { "RomFS mount failed: ${e.message}" }
        if (!status.contains("mounted")) return status
        val top = NativeBridge.romFsList("").lineSequence().filter { it.isNotEmpty() }.take(8).joinToString(", ")
        return "$status. Top level: ${if (top.isEmpty()) "(empty)" else top}"
    }
}
