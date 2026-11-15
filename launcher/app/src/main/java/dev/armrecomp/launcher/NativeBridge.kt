package dev.armrecomp.launcher

object NativeBridge {
    val loaded: Boolean = try { System.loadLibrary("armrecomp_native"); true } catch (_: UnsatisfiedLinkError) { false }
    external fun engineStatus(): String
    /** Takes ownership of [fd] (pass ParcelFileDescriptor.detachFd()); native code closes it. */
    external fun listPfs0(fd: Int): String
    external fun runSelfTests(): String
    /** Loads the user's image.bin at [base] and runs the recompiled entry point. Returns a status message. */
    external fun runGame(imagePath: String, base: Long): String
    /** Number of recompiled functions linked into this build (0 = empty table, nothing generated yet). */
    external fun functionCount(): Int
    /** JSON: guest regions, SVC statistics, last error, guest debug output. Safe to poll while a game runs. */
    external fun diagnostics(): String
    /** Text report from a Vulkan instance + physical device probe (no rendering). */
    external fun vulkanProbe(): String
    /** Classifies a file by its plain header. Takes ownership of [fd]. Returns "kind<TAB>detail". Never decrypts. */
    external fun probeFile(fd: Int, name: String): String
}
