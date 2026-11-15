// Host-side test for the engine core: g++ -std=c++17 -I../app/src/main/cpp host_test.cpp ../app/src/main/cpp/{interp,pfs0,selftest}.cpp
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "detect.h"
#include "pfs0.h"
#include "selftest.h"

static void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((x >> (8*i)) & 0xFF); }
static void put64(std::vector<uint8_t>& v, uint64_t x) { for (int i = 0; i < 8; ++i) v.push_back((x >> (8*i)) & 0xFF); }

static std::vector<uint8_t> makePfs0(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
  std::string strs; std::vector<uint32_t> nameOff;
  for (auto& f : files) { nameOff.push_back((uint32_t)strs.size()); strs += f.first; strs.push_back('\0'); }
  std::vector<uint8_t> v; v.insert(v.end(), {'P','F','S','0'});
  put32(v, (uint32_t)files.size()); put32(v, (uint32_t)strs.size()); put32(v, 0);
  uint64_t off = 0;
  for (size_t i = 0; i < files.size(); ++i) { put64(v, off); put64(v, files[i].second.size()); put32(v, nameOff[i]); put32(v, 0); off += files[i].second.size(); }
  v.insert(v.end(), strs.begin(), strs.end());
  for (auto& f : files) v.insert(v.end(), f.second.begin(), f.second.end());
  return v;
}

static int fdFor(const std::vector<uint8_t>& data, const char* path) {
  FILE* f = fopen(path, "wb"); fwrite(data.data(), 1, data.size(), f); fclose(f);
  return open(path, O_RDONLY);
}

static int fails = 0;
static void check(const char* n, bool ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); if (!ok) ++fails; }

int main() {
  bool ok = false; printf("%s", recomp::runSelfTests(&ok).c_str()); if (!ok) ++fails;

  std::vector<recomp::Pfs0Entry> e; std::string err;
  auto good = makePfs0({{"a.cnmt.nca", {1,2,3}}, {"b.tik", {9,9}}, {"c.nca", std::vector<uint8_t>(100, 7)}});
  int fd = fdFor(good, "/tmp/good.pfs0");
  check("parse good PFS0", recomp::parsePfs0(fd, e, err) && e.size() == 3 && e[0].name == "a.cnmt.nca" && e[2].size == 100);
  check("data offsets correct", e.size() == 3 && good[e[1].offset] == 9 && good[e[2].offset] == 7);
  close(fd);

  auto bad = good; memcpy(bad.data(), "XXXX", 4);
  fd = fdFor(bad, "/tmp/bad.pfs0");
  check("reject bad magic", !recomp::parsePfs0(fd, e, err)); close(fd);

  auto trunc = good; trunc.resize(trunc.size() - 50);
  fd = fdFor(trunc, "/tmp/trunc.pfs0");
  check("reject entry data beyond EOF", !recomp::parsePfs0(fd, e, err)); close(fd);

  auto huge = good; huge[4] = 0xFF; huge[5] = 0xFF; huge[6] = 0xFF; huge[7] = 0x7F;  // count = 0x7FFFFFFF
  fd = fdFor(huge, "/tmp/huge.pfs0");
  check("reject absurd entry count", !recomp::parsePfs0(fd, e, err)); close(fd);

  auto ovf = good; for (int i = 0; i < 8; ++i) ovf[16 + 8 + i] = 0xFF;  // entry0 size = 2^64-1
  fd = fdFor(ovf, "/tmp/ovf.pfs0");
  check("reject size overflow", !recomp::parsePfs0(fd, e, err)); close(fd);

  // sparse file with a >4 GiB payload offset: verifies 64-bit offsets
  auto small = makePfs0({{"big.nca", {5}}});
  fd = fdFor(small, "/tmp/sparse.pfs0"); close(fd);
  fd = open("/tmp/sparse.pfs0", O_RDWR);
  ftruncate(fd, (off_t)5ull * 1024 * 1024 * 1024);
  check("parse file > 4 GiB", recomp::parsePfs0(fd, e, err) && e.size() == 1); close(fd);

  // ---- detect.cpp: plain-header recognition ----
  {
    auto probe = [&](const std::vector<uint8_t>& d, const char* path, const char* name) {
      int f = fdFor(d, path); recomp::Probe p = recomp::probeFile(f, name); close(f); return p;
    };
    auto nsp = probe(makePfs0({{"a.cnmt.nca", {1}}, {"b.nca", {2}}, {"c.tik", {3}}, {"d.cert", {4}}}), "/tmp/p_nsp", "game.NSP");
    check("detect nsp", nsp.kind == "nsp" && nsp.detail.find("4 entries: 2 .nca") != std::string::npos && nsp.detail.find("1 .tik") != std::string::npos);

    std::vector<uint8_t> nso(0x100, 0);
    memcpy(nso.data(), "NSO0", 4); nso[4] = 0; nso[0xC] = 7; nso[0x18] = 0x10; nso[0x28] = 0x20; nso[0x38] = 0x30; nso[0x3C] = 0x40;
    for (int i = 0; i < 20; ++i) nso[0x40 + i] = (uint8_t)(0xA0 + i);
    auto n = probe(nso, "/tmp/p_nso", "main");
    check("detect nso + build id", n.kind == "nso" && n.detail.find("text 16, rodata 32, data 48, bss 64") != std::string::npos &&
          n.detail.find("compressed segments: text rodata data") != std::string::npos &&
          n.detail.find("build id a0a1a2a3a4a5a6a7a8a9aaabacadaeaf" "b0b1b2b3") != std::string::npos);

    std::vector<uint8_t> npdm(0x200, 0);
    memcpy(npdm.data(), "META", 4); npdm[0x70] = 0x80; memcpy(npdm.data() + 0x80, "ACI0", 4);
    const uint8_t tid[8] = {0x00, 0xE0, 0x11, 0x00, 0xF0, 0x7E, 0x00, 0x01};   // little-endian 0x01007EF00011E000
    memcpy(npdm.data() + 0x90, tid, 8);
    auto m = probe(npdm, "/tmp/p_npdm", "main.npdm");
    check("detect npdm title id", m.kind == "npdm" && m.detail.find("01007ef00011e000") != std::string::npos);

    std::vector<uint8_t> xci(0x400, 0); memcpy(xci.data() + 0x100, "HEAD", 4);
    check("detect xci", probe(xci, "/tmp/p_xci", "g.xci").kind == "xci");

    std::vector<uint8_t> enc(0x300, 0x5A);   // looks like random encrypted data
    check("nca by name, content never read", probe(enc, "/tmp/p_nca", "x.nca").kind == "nca");
    check("unknown file", probe(enc, "/tmp/p_unk", "readme.txt").kind == "other");
    check("image.bin", probe(enc, "/tmp/p_img", "image.bin").kind == "image");
    auto bad = makePfs0({{"x.nca", {1, 2, 3}}}); bad.resize(bad.size() - 2);
    check("truncated nsp flagged", probe(bad, "/tmp/p_bad", "t.nsp").kind == "nsp-bad");
  }

  printf(fails ? "\n%d FAILURES\n" : "\nall host tests passed\n", fails);
  return fails != 0;
}
