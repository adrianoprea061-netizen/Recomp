package dev.armrecomp.launcher

object NativeBridge {
    val loaded: Boolean = try { System.loadLibrary("armrecomp_native"); true } catch (_: UnsatisfiedLinkError) { false }

    external fun engineStatus(): String
    external fun listPfs0(fd: Int): String
    external fun analyzeNso(path: String): String
    external fun inspectXci(fd: Int): String
    external fun inspectRomFs(fd: Int): String
    external fun runSelfTests(): String
    external fun runGame(imagePath: String, base: Long): String
    external fun functionCount(): Int
    external fun diagnostics(): String
    external fun vulkanProbe(): String
    external fun probeFile(fd: Int, name: String): String
    external fun mountRomFsImage(fd: Int): String
    external fun mountRomFsDir(path: String): String
    external fun unmountRomFs()
    external fun romFsList(path: String): String
    external fun romFsStat(path: String): String
    external fun romFsRead(path: String, offset: Long, length: Int): String
}
