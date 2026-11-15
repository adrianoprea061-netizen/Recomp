#pragma once
// Recognises game files by their PLAIN headers only. Nothing here decrypts, derives keys or opens
// encrypted payloads: .nca files are reported by name and never read.
#include <string>

namespace recomp {

struct Probe {
  std::string kind;    // nsp | nsp-bad | xci | nso | npdm | nca | image | other
  std::string detail;  // one human-readable line
};

// `fd` stays owned by the caller. `name` is the file's display name (extension hints only).
Probe probeFile(int fd, const std::string& name);

}  // namespace recomp
