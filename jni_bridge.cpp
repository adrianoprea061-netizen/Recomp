#include <jni.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <iomanip>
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


static uint64_t le64(const unsigned char* p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}

// Takes ownership of fd. This is a structural header check only; it does not
// extract files or implement the game's Horizon filesystem services.
JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_inspectRomfs(JNIEnv* env, jobject, jint fd) {
  unsigned char h[0x50]{};
  struct stat st{};
  std::string report;
  if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(h)) {
    report = "RomFS error: file is too small or cannot be stat'ed.";
  } else if (pread(fd, h, sizeof(h), 0) != (ssize_t)sizeof(h)) {
    report = "RomFS error: cannot read the 0x50-byte header.";
  } else {
    const uint64_t fileSize = (uint64_t)st.st_size;
    const uint64_t headerSize = le64(h + 0x00);
    const uint64_t dirHashOff = le64(h + 0x08), dirHashSize = le64(h + 0x10);
    const uint64_t dirMetaOff = le64(h + 0x18), dirMetaSize = le64(h + 0x20);
    const uint64_t fileHashOff = le64(h + 0x28), fileHashSize = le64(h + 0x30);
    const uint64_t fileMetaOff = le64(h + 0x38), fileMetaSize = le64(h + 0x40);
    const uint64_t fileDataOff = le64(h + 0x48);
    auto rangeOK = [fileSize](uint64_t o, uint64_t n) { return o <= fileSize && n <= fileSize - o; };
    bool ok = headerSize >= 0x50 && headerSize <= fileSize &&
      rangeOK(dirHashOff, dirHashSize) && rangeOK(dirMetaOff, dirMetaSize) &&
      rangeOK(fileHashOff, fileHashSize) && rangeOK(fileMetaOff, fileMetaSize) &&
      fileDataOff <= fileSize;
    std::ostringstream out;
    out << "RomFS header inspection\nFile size: " << fileSize << " bytes\n"
        << "Header size: 0x" << std::hex << headerSize << std::dec << "\n"
        << "Directory hash table: 0x" << std::hex << dirHashOff << " + 0x" << dirHashSize << "\n"
        << "Directory metadata: 0x" << dirMetaOff << " + 0x" << dirMetaSize << "\n"
        << "File hash table: 0x" << fileHashOff << " + 0x" << fileHashSize << "\n"
        << "File metadata: 0x" << fileMetaOff << " + 0x" << fileMetaSize << "\n"
        << "File data offset: 0x" << fileDataOff << std::dec << "\n"
        << (ok ? "Header ranges look structurally plausible." : "Invalid header size or section range.")
        << "\nThis does not yet provide the game's RomFS service layer.";
    report = out.str();
  }
  close(fd);
  return env->NewStringUTF(report.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runSelfTests(JNIEnv* env, jobject) {
  bool ok = false;
  std::string s = recomp::runSelfTests(&ok);
  s += ok ? "\nAll engine self-tests passed." : "\nSOME TESTS FAILED.";
  return env->NewStringUTF(s.c_str());
}

}  // extern "C"
