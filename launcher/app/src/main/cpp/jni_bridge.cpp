#include <jni.h>
#include <unistd.h>
#include <string>
#include <vector>
#include "detect.h"
#include "hfs0.h"
#include "pfs0.h"
#include "romfs.h"
#include "selftest.h"

std::string vk_probe();   // vk_probe.cpp

namespace {
std::string jniSafeAscii(const std::string& input) {
  std::string output;
  output.reserve(input.size());
  for (unsigned char c : input) output += c < 0x80 ? static_cast<char>(c) : '?';
  return output;
}
}

extern "C" {

JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_engineStatus(JNIEnv* env, jobject) {
  return env->NewStringUTF("ARM64 engine core loaded: IR interpreter + native PFS0/HFS0/RomFS readers. "
                           "Game-specific lifter/runtime not integrated yet.");
}

// Takes ownership of fd (Kotlin passes ParcelFileDescriptor.detachFd()).
JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_listPfs0(JNIEnv* env, jobject, jint fd) {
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
      s += std::to_string(i + 1) + ". " + entries[i].name + " - " +
           std::to_string(entries[i].size) + " bytes @ " + std::to_string(entries[i].offset) + "\n";
    s += "\nDirectory metadata only; no decryption or extraction.";
  }
  return env->NewStringUTF(jniSafeAscii(s).c_str());
}

JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_inspectXci(JNIEnv* env, jobject, jint fd) {
  std::string report, err;
  bool ok = recomp::inspectXci(fd, report, err);
  close(fd);
  return env->NewStringUTF(jniSafeAscii(ok ? report : "XCI error: " + err).c_str());
}

JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_inspectRomFs(JNIEnv* env, jobject, jint fd) {
  recomp::RomFsInfo info;
  std::string err;
  bool ok = recomp::inspectRomFs(fd, info, err, 40);
  close(fd);
  if (!ok) return env->NewStringUTF(jniSafeAscii("RomFS error: " + err).c_str());

  std::string out = "RomFS valid: " + std::to_string(info.directories) + " dirs, " +
                    std::to_string(info.files) + " files\n";
  for (const auto& entry : info.sample) out += "  " + entry.path + "\n";
  return env->NewStringUTF(jniSafeAscii(out).c_str());
}

JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_runSelfTests(JNIEnv* env, jobject) {
  bool ok = false;
  std::string s = recomp::runSelfTests(&ok);
  s += ok ? "\nAll engine self-tests passed." : "\nSOME TESTS FAILED.";
  return env->NewStringUTF(jniSafeAscii(s).c_str());
}

// Takes ownership of fd. Returns "kind<TAB>detail" (see detect.h).
JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_probeFile(JNIEnv* env, jobject, jint fd, jstring name) {
  const char* n = env->GetStringUTFChars(name, nullptr);
  std::string nm = n ? n : "";
  if (n) env->ReleaseStringUTFChars(name, n);
  recomp::Probe p = recomp::probeFile(fd, nm);
  close(fd);
  return env->NewStringUTF(jniSafeAscii(p.kind + "\t" + p.detail).c_str());
}

JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_vulkanProbe(JNIEnv* env, jobject) {
  return env->NewStringUTF(jniSafeAscii(vk_probe()).c_str());
}

}  // extern "C"
