#include <jni.h>

// JNI seam for a separately licensed ARM64 recompilation engine.
// This stub intentionally performs no decryption and no game execution.
extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_engineStatus(JNIEnv* env, jobject) {
    return env->NewStringUTF("ARM64 native bridge loaded; game-specific engine is not integrated.");
}
