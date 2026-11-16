package dev.armrecomp.launcher

object NativeBridge {
    val loaded: Boolean = try { System.loadLibrary("armrecomp_native"); true } catch (_: UnsatisfiedLinkError) { false }
    external fun engineStatus(): String
    /** Takes ownership of [fd] (pass ParcelFileDescriptor.detachFd()); native code closes it. */
    external fun listPfs0(fd: Int): String
    /** Inspect XCI HEAD/HFS0 partition metadata. Takes ownership of [fd]; does not decrypt payloads. */
    external fun inspectXci(fd: Int): String
    /** Validate and list sample paths from a plain RomFS image. Takes ownership of [fd]. */
    external fun inspectRomFs(fd: Int): String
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
    /** Read-only RomFS by path. Mount a plain RomFS image (fd ownership passes to native) or an extracted folder. Nothing is decrypted. */
    external fun mountRomFsImage(fd: Int): String
    external fun mountRomFsDir(path: String): String
    external fun unmountRomFs()
    /** One name per line, directories end in '/'. Empty if the directory does not exist or nothing is mounted. */
    external fun romFsList(path: String): String
    /** "file <size>", "dir" or "missing". */
    external fun romFsStat(path: String): String
    /** Short hex/ascii preview of a file range (diagnostics). */
    external fun romFsRead(path: String, offset: Long, length: Int): String
}
