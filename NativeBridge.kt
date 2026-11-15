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
}
