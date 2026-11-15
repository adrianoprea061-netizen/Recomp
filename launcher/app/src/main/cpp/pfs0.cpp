#include "pfs0.h"
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>

namespace recomp {

static bool preadExact(int fd, void* buf, size_t n, uint64_t off) {
  auto* p = static_cast<uint8_t*>(buf);
  while (n > 0) {
    ssize_t r = pread(fd, p, n, (off_t)off);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    p += r; n -= (size_t)r; off += (uint64_t)r;
  }
  return true;
}

static uint32_t le32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t le64(const uint8_t* p) { return le32(p) | ((uint64_t)le32(p + 4) << 32); }

bool parsePfs0(int fd, std::vector<Pfs0Entry>& out, std::string& err) {
  out.clear();
  struct stat st;
  if (fstat(fd, &st) != 0) { err = "fstat failed"; return false; }
  const uint64_t fileSize = (uint64_t)st.st_size;

  uint8_t h[16];
  if (!preadExact(fd, h, sizeof h, 0)) { err = "file too small or not seekable"; return false; }
  if (std::memcmp(h, "PFS0", 4) != 0) { err = "PFS0 signature not found"; return false; }

  const uint32_t count = le32(h + 4), strSize = le32(h + 8);
  if (count > 100000) { err = "implausible entry count"; return false; }
  if (strSize > (64u << 20)) { err = "implausible string table size"; return false; }

  const uint64_t tableBytes = (uint64_t)count * 0x18;
  const uint64_t dataStart = 16 + tableBytes + strSize;
  if (dataStart > fileSize) { err = "truncated directory"; return false; }

  std::vector<uint8_t> table(tableBytes), strs(strSize);
  if (tableBytes && !preadExact(fd, table.data(), table.size(), 16)) { err = "truncated entry table"; return false; }
  if (strSize && !preadExact(fd, strs.data(), strs.size(), 16 + tableBytes)) { err = "truncated string table"; return false; }

  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* e = table.data() + (size_t)i * 0x18;
    const uint64_t off = le64(e), size = le64(e + 8);
    const uint32_t nameOff = le32(e + 16);
    if (nameOff >= strSize) { err = "entry " + std::to_string(i) + ": bad name offset"; return false; }
    const void* nul = std::memchr(strs.data() + nameOff, 0, strSize - nameOff);
    if (!nul) { err = "entry " + std::to_string(i) + ": unterminated name"; return false; }
    // overflow-safe bounds check: dataStart + off + size <= fileSize
    if (off > fileSize - dataStart || size > fileSize - dataStart - off) {
      err = "entry " + std::to_string(i) + ": data outside file"; return false;
    }
    out.push_back({std::string(reinterpret_cast<const char*>(strs.data() + nameOff)), dataStart + off, size});
  }
  return true;
}

}  // namespace recomp
