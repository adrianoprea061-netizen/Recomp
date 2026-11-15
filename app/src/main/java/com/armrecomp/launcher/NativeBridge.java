package com.armrecomp.launcher;

public final class NativeBridge {
    public static final boolean loaded;
    static { boolean ok; try { System.loadLibrary("armrecomp_native"); ok = true; } catch (UnsatisfiedLinkError e) { ok = false; } loaded = ok; }
    private NativeBridge() {}
    public static native String engineStatus();
    public static native String listPfs0(int fd);
    public static native String runSelfTests();
    public static native String runGame(String imagePath, long base);
    public static native int functionCount();
    public static native String runtimeDiagnostics();
}
