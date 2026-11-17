package dev.armrecomp.launcher

fun interface NativeProgressCallback {
    fun onProgress(percent: Int, message: String): Boolean
}

object NativeBridge {
    val loaded: Boolean = try {
        System.loadLibrary("armrecomp_native")
        true
    } catch (_: UnsatisfiedLinkError) {
        false
    }

    fun liftNsoToCpp(
        nsoPath: String,
        outDir: String,
        baseAddr: Long = 0x08000000L,
        funcsPerFile: Int = 400,
        callback: NativeProgressCallback
    ): Boolean {
        if (!loaded) return false
        return nativeLiftNsoToCpp(nsoPath, outDir, baseAddr, funcsPerFile, callback)
    }

    external fun loadGeneratedModule(privatePath: String): String
    external fun generatedModuleStatus(): String
    external fun engineStatus(): String
    external fun listPfs0(fd: Int): String
    external fun inspectXci(fd: Int): String
    external fun inspectRomFs(fd: Int): String
    external fun runSelfTests(): String
    external fun runGame(imagePath: String, baseAddr: Long): String
    external fun functionCount(): Int
    external fun diagnostics(): String
    external fun analyzeNso(path: String): String
    external fun mountRomFsImage(fd: Int): String
    external fun mountRomFsDir(path: String): String
    external fun unmountRomFs()
    external fun romFsList(path: String): String
    external fun romFsStat(path: String): String
    external fun romFsRead(path: String, offset: Long, length: Int): String
    external fun vulkanProbe(): String
    external fun probeFile(fd: Int, name: String): String

    private external fun nativeLiftNsoToCpp(
        nsoPath: String,
        outDir: String,
        baseAddr: Long,
        funcsPerFile: Int,
        callback: NativeProgressCallback
    ): Boolean
}
