#include "detect.h"
#include "pfs0.h"
#include <sys/stat.h>
#include <unistd.h>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace recomp {
namespace {

size_t readAt(int fd, void* buf, size_t n, uint64_t off) {
  auto* p = static_cast<uint8_t*>(buf);
  size_t got = 0;
  while (got < n) {
    ssize_t r = pread(fd, p + got, n - got, (off_t)(off + got));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) break;
    got += (size_t)r;
  }
  return got;
}
uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint64_t le64(const uint8_t* p) { return le32(p) | ((uint64_t)le32(p + 4) << 32); }

std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
bool endsWith(const std::string& s, const char* suf) {
  size_t n = std::strlen(suf);
  return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}
std::string hexTrim(const uint8_t* p, size_t n) {
  while (n > 0 && p[n - 1] == 0) --n;
  std::string o;
  char b[3];
  for (size_t i = 0; i < n; ++i) { std::snprintf(b, sizeof b, "%02x", p[i]); o += b; }
  return o;
}
std::string num(unsigned long long v) { return std::to_string(v); }

}  // namespace

Probe probeFile(int fd, const std::string& name) {
  const std::string ln = lower(name);

  // Encrypted content archives are never opened: classify by name only.
  if (endsWith(ln, ".nca")) return {"nca", "encrypted content archive (listed only, never opened or decrypted)"};

  struct stat st {};
  const uint64_t size = fstat(fd, &st) == 0 ? (uint64_t)st.st_size : 0;
  uint8_t h[0x200] = {};
  const size_t got = readAt(fd, h, sizeof h, 0);

  if (got >= 4 && std::memcmp(h, "PFS0", 4) == 0) {
    std::vector<Pfs0Entry> e;
    std::string err;
    if (!parsePfs0(fd, e, err)) return {"nsp-bad", "PFS0 header present but the directory is invalid: " + err};
    unsigned nca = 0, tik = 0, cert = 0, cnmt = 0;
    for (const auto& x : e) {
      const std::string n = lower(x.name);
      if (endsWith(n, ".cnmt.nca")) ++cnmt;
      else if (endsWith(n, ".nca")) ++nca;
      else if (endsWith(n, ".tik")) ++tik;
      else if (endsWith(n, ".cert")) ++cert;
    }
    return {"nsp", "PFS0 container, " + num(e.size()) + " entries: " + num(nca + cnmt) + " .nca (encrypted, not opened), " +
                       num(tik) + " .tik, " + num(cert) + " .cert, " + num(size >> 20) + " MB"};
  }

  if (got >= 0x60 && std::memcmp(h, "NSO0", 4) == 0) {
    const uint32_t flags = le32(h + 0x0C);
    std::string d = "NSO executable v" + num(le32(h + 4)) + ": text " + num(le32(h + 0x18)) + ", rodata " + num(le32(h + 0x28)) +
                    ", data " + num(le32(h + 0x38)) + ", bss " + num(le32(h + 0x3C)) + " bytes; compressed segments: " +
                    ((flags & 1) ? "text " : "") + ((flags & 2) ? "rodata " : "") + ((flags & 4) ? "data " : "");
    if (!(flags & 7)) d += "none ";
    return {"nso", d + "build id " + hexTrim(h + 0x40, 0x20)};
  }

  if (got >= 0x80 && std::memcmp(h, "META", 4) == 0) {
    const uint32_t aci = le32(h + 0x70);
    uint8_t a[0x18] = {};
    if (aci >= 0x80 && readAt(fd, a, sizeof a, aci) == sizeof a && std::memcmp(a, "ACI0", 4) == 0) {
      char b[40];
      std::snprintf(b, sizeof b, "%016llx", (unsigned long long)le64(a + 0x10));
      return {"npdm", std::string("program metadata (NPDM), title id ") + b};
    }
    return {"npdm", "program metadata (NPDM), access-control block not readable"};
  }

  if (size >= 0x104) {
    uint8_t m[4] = {};
    if (readAt(fd, m, 4, 0x100) == 4 && std::memcmp(m, "HEAD", 4) == 0)
      return {"xci", "XCI cartridge image, " + num(size >> 20) + " MB (partitions are not read here)"};
  }

  // Plain RomFS image (no magic number): strict header validation. Header size 0x50, four tables in order inside the file,
  // and a root directory entry with parent 0 and an empty name.
  if (got >= 0x50 && size >= 0x50 && le64(h) == 0x50) {
    const uint64_t dh = le64(h + 8), dhs = le64(h + 16), dm = le64(h + 24), dms = le64(h + 32), fh = le64(h + 40), fhs = le64(h + 48),
                   fm = le64(h + 56), fms = le64(h + 64), data = le64(h + 72);
    auto ok = [&](uint64_t off, uint64_t len) { return off <= size && len <= size - off; };
    if (dh >= 0x50 && ok(dh, dhs) && dm >= dh + dhs && ok(dm, dms) && dms >= 24 && fh >= dm + dms && ok(fh, fhs) && fm >= fh + fhs &&
        ok(fm, fms) && data >= fm + fms && data <= size) {
      uint8_t root[24] = {};
      if (readAt(fd, root, sizeof root, dm) == sizeof root && le32(root) == 0 && le32(root + 20) == 0)
        return {"romfs", "RomFS image, " + num(size >> 20) + " MB (plain, not decrypted)"};
    }
  }

  if (ln == "image.bin") return {"image", "recompiler image, " + num(size) + " bytes"};
  return {"other", num(size) + " bytes, not recognised"};
}

}  // namespace recomp
