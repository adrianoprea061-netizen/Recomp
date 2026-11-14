package dev.armrecomp.launcher

object NativeBridge {
    init { try { System.loadLibrary("armrecomp_native") } catch (_: UnsatisfiedLinkError) {} }
    external fun engineStatus(): String
}
