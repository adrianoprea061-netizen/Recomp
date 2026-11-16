#include <jni.h>
#include <unistd.h>
#include <string>
#include <cctype>
#include <cstring>
#include <vector>
#include "detect.h"
#include "hfs0.h"
#include "pfs0.h"
#include "romfs.h"
#include "selftest.h"
#include "nso_analyzer.h"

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
Java_dev_armrecomp_launcher_NativeBridge_analyzeNso(JNIEnv* env, jobject, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string filePath = p ? p : "";
  if (p) env->ReleaseStringUTFChars(path, p);
  return env->NewStringUTF(jniSafeAscii(recomp::analyzeNsoFile(filePath)).c_str());
}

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
    size_t nca = 0, tik = 0, cert = 0, plainRomfs = 0, plainExe = 0;
    for (const auto& entry : entries) {
      std::string name = entry.name;
      for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      auto ends = [&](const char* suffix) {
        const size_t n = std::strlen(suffix);
        return name.size() >= n && name.compare(name.size() - n, n, suffix) == 0;
      };
      if (ends(".nca")) ++nca;
      else if (ends(".tik")) ++tik;
      else if (ends(".cert")) ++cert;
      else if (ends(".romfs") || name == "romfs.bin") ++plainRomfs;
      else if (ends(".nso") || name == "main" || name == "sdk" || name == "subsdk0") ++plainExe;
    }
    s = "PFS0 / NSP directory: " + std::to_string(entries.size()) + " entries\n";
    s += "NCA archives: " + std::to_string(nca) + " | tickets: " + std::to_string(tik) +
         " | certificates: " + std::to_string(cert) + "\n";
    s += "Direct plain RomFS-like entries: " + std::to_string(plainRomfs) +
         " | direct executable-like entries: " + std::to_string(plainExe) + "\n\n";
    for (size_t i = 0; i < entries.size(); ++i)
      s += std::to_string(i + 1) + ". " + entries[i].name + " - " +
           std::to_string(entries[i].size) + " bytes @ " + std::to_string(entries[i].offset) + "\n";
    s += "\nCONVERSION READINESS: ";
    if (nca > 0 && plainRomfs == 0 && plainExe == 0)
      s += "container holds NCA archives, not a ready-to-mount romfs.bin or ExeFS set. This launcher does not decrypt or unpack NCA payloads.";
    else if (plainRomfs > 0 || plainExe > 0)
      s += "possible plain asset entries were found by filename; their payloads still need independent format validation and are not extracted by this inspector.";
    else
      s += "no direct RomFS or executable payloads identified. The listing is metadata only.";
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
