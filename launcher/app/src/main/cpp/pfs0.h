#pragma once
// Read-only PFS0 (NSP container) directory parser. Uses pread() on a file
// descriptor with 64-bit offsets so multi-GB files work without loading them.
// Directory metadata only: no decryption, no payload extraction.
#include <cstdint>
#include <string>
#include <vector>

namespace recomp {

struct Pfs0Entry {
  std::string name;
  uint64_t offset;  // absolute offset in the file
  uint64_t size;
};

bool parsePfs0(int fd, std::vector<Pfs0Entry>& out, std::string& err);

}  // namespace recomp
