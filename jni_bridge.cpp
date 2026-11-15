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
#include "hfs0.h"
#include "romfs.h"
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


// Takes ownership of fd. Reads XCI HEAD and HFS0 partition directory metadata only.
JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_inspectXci(JNIEnv* env, jobject, jint fd) {
  std::string report, err;
  bool ok = recomp::inspectXci(fd, report, err);
  close(fd);
  if (!ok) report = "XCI inspection error: " + err;
  return env->NewStringUTF(report.c_str());
}

// Takes ownership of fd. Walks RomFS directory/file metadata only; payloads stay on disk.
JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_inspectRomfs(JNIEnv* env, jobject, jint fd) {
  recomp::RomFsInfo info; std::string err;
  bool ok = recomp::inspectRomFs(fd, info, err, 80);
  close(fd);
  std::ostringstream out;
  if (!ok) out << "RomFS error: " << err;
  else {
    out << "RomFS metadata inspection\nFile size: " << info.file_size << " bytes\n"
        << "Directories: " << info.directories << "\nFiles: " << info.files << "\n"
        << "Directory metadata: 0x" << std::hex << info.dir_meta_offset << " + 0x" << info.dir_meta_size << "\n"
        << "File metadata: 0x" << info.file_meta_offset << " + 0x" << info.file_meta_size << "\n"
        << "File data offset: 0x" << info.file_data_offset << std::dec << "\n\n"
        << "First entries (up to 80):\n";
    for (const auto& e : info.sample)
      out << (e.directory ? "[DIR]  " : "[FILE] ") << e.path << (e.directory ? "" : "  (" + std::to_string(e.size) + " bytes)") << "\n";
    out << "\nMetadata only. File contents are not extracted or decrypted.";
  }
  return env->NewStringUTF(out.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runSelfTests(JNIEnv* env, jobject) {
  bool ok = false;
  std::string s = recomp::runSelfTests(&ok);
  s += ok ? "\nAll engine self-tests passed." : "\nSOME TESTS FAILED.";
  return env->NewStringUTF(s.c_str());
}

}  // extern "C"
