package dev.botwrecomp

object NativeBridge {
    init { System.loadLibrary("botw_native") }
    /** Loads the user's image.bin at [base] and runs the recompiled entry. Returns a status message. */
    external fun run(imagePath: String, base: Long): String
    external fun functionCount(): Int
}
