#include <jni.h>
#include <unistd.h>
#include <string>
#include <vector>
#include "pfs0.h"
#include "selftest.h"

extern "C" {

JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_engineStatus(JNIEnv* env, jobject) {
  return env->NewStringUTF("ARM64 engine core loaded: IR interpreter + native PFS0 reader. "
                           "Game-specific lifter/runtime not integrated yet.");
}

// Takes ownership of fd (Kotlin passes ParcelFileDescriptor.detachFd()).
JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_listPfs0(JNIEnv* env, jobject, jint fd) {
  std::vector<recomp::Pfs0Entry> entries;
  std::string err;
  bool ok = recomp::parsePfs0(fd, entries, err);
  close(fd);
  std::string s;
  if (!ok) {
    s = "PFS0 error: " + err;
  } else {
    s = "PFS0 directory: " + std::to_string(entries.size()) + " entries\n\n";
    for (size_t i = 0; i < entries.size(); ++i)
      s += std::to_string(i + 1) + ". " + entries[i].name + " — " +
           std::to_string(entries[i].size) + " bytes @ " + std::to_string(entries[i].offset) + "\n";
    s += "\nDirectory metadata only; no decryption or extraction.";
  }
  return env->NewStringUTF(s.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runSelfTests(JNIEnv* env, jobject) {
  bool ok = false;
  std::string s = recomp::runSelfTests(&ok);
  s += ok ? "\nAll engine self-tests passed." : "\nSOME TESTS FAILED.";
  return env->NewStringUTF(s.c_str());
}

}  // extern "C"
