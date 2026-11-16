package dev.armrecomp.launcher

import android.content.Context
import android.net.Uri

fun interface NativeProgressCallback {
    fun onProgress(percent: Int, message: String): Boolean
}

object NativeBridge {
    val loaded: Boolean = try {
        System.loadLibrary("armrecomp_engine")
        true
    } catch (_: UnsatisfiedLinkError) {
        false
    }

    fun decryptAndMergePackage(
        context: Context,
        baseGameUri: String,
        updateNspUri: String,
        prodKeysUri: String,
        outExefsDir: String,
        outRomfsPath: String,
        callback: NativeProgressCallback
    ): Boolean {
        val resolver = context.contentResolver
        val basePfd = resolver.openFileDescriptor(Uri.parse(baseGameUri), "r") ?: return false
        val updPfd = resolver.openFileDescriptor(Uri.parse(updateNspUri), "r") ?: run {
            basePfd.close()
            return false
        }
        val keysPfd = resolver.openFileDescriptor(Uri.parse(prodKeysUri), "r") ?: run {
            updPfd.close()
            basePfd.close()
            return false
        }

        return try {
            nativeDecryptAndMergePackage(
                baseGameFd = basePfd.fd,
                updateNspFd = updPfd.fd,
                prodKeysFd = keysPfd.fd,
                outExefsDir = outExefsDir,
                outRomfsPath = outRomfsPath,
                callback = callback
            )
        } finally {
            keysPfd.close()
            updPfd.close()
            basePfd.close()
        }
    }

    fun unpackNsoWithProgress(
        nsoPath: String,
        outUnpackedPath: String,
        callback: NativeProgressCallback
    ): Boolean = nativeUnpackNso(nsoPath, outUnpackedPath, callback)

    fun liftExecutableToCpp(
        unpackedPath: String,
        outCppDir: String,
        callback: NativeProgressCallback
    ): Boolean = nativeLiftExecutableToCpp(unpackedPath, outCppDir, callback)

    fun compileLiftedCpp(
        cppDir: String,
        outSoPath: String,
        callback: NativeProgressCallback
    ): Boolean = nativeCompileLiftedCpp(cppDir, outSoPath, callback)

    fun vulkanProbe(): String = if (!loaded) {
        "Native library not loaded."
    } else {
        runCatching { nativeVulkanProbe() }
            .getOrElse { "probe failed: ${it.message ?: it::class.java.simpleName}" }
    }

    fun diagnostics(): String = if (!loaded) {
        "{\"regions\":[],\"svc\":[],\"functions\":0,\"guest_reserved\":0,\"heap_size\":0,\"last_error\":\"\",\"debug_output\":\"\"}"
    } else {
        runCatching { nativeDiagnostics() }
            .getOrElse { "{\"last_error\":\"diagnostics unavailable: ${it.message ?: it::class.java.simpleName}\"}" }
    }

    private external fun nativeDecryptAndMergePackage(
        baseGameFd: Int,
        updateNspFd: Int,
        prodKeysFd: Int,
        outExefsDir: String,
        outRomfsPath: String,
        callback: NativeProgressCallback
    ): Boolean

    private external fun nativeUnpackNso(
        nsoPath: String,
        outUnpackedPath: String,
        callback: NativeProgressCallback
    ): Boolean

    private external fun nativeLiftExecutableToCpp(
        unpackedPath: String,
        outCppDir: String,
        callback: NativeProgressCallback
    ): Boolean

    private external fun nativeCompileLiftedCpp(
        cppDir: String,
        outSoPath: String,
        callback: NativeProgressCallback
    ): Boolean

    private external fun nativeVulkanProbe(): String
    private external fun nativeDiagnostics(): String
}
