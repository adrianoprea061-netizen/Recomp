#include "romfs.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace recomp {
namespace {
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr uint32_t kMaxEntries = 1000000;
uint32_t u32(const unsigned char* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t u64(const unsigned char* p) { return uint64_t(u32(p)) | (uint64_t(u32(p + 4)) << 32); }
bool readAt(int fd, uint64_t off, void* dst, size_t n) {
  auto* p = static_cast<unsigned char*>(dst);
  size_t done = 0;
  while (done < n) {
    ssize_t r = pread(fd, p + done, n - done, static_cast<off_t>(off + done));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    done += static_cast<size_t>(r);
  }
  return true;
}
bool range(uint64_t off, uint64_t len, uint64_t total) { return off <= total && len <= total - off; }
bool nameAt(int fd, uint64_t base, uint64_t area_size, uint32_t rel, uint32_t len, std::string& out) {
  if ((len & 1u) || len > 0x8000 || !range(rel, len, area_size)) return false;
  std::vector<unsigned char> raw(len);
  if (len && !readAt(fd, base + rel, raw.data(), len)) return false;
  out.clear();
  // RomFS names are UTF-16LE. Preserve ASCII; replace other code units safely for diagnostics.
  for (size_t i = 0; i < raw.size(); i += 2) {
    uint16_t c = uint16_t(raw[i]) | (uint16_t(raw[i + 1]) << 8);
    if (c >= 0x20 && c <= 0x7e) out.push_back(static_cast<char>(c));
    else if (c == '/' || c == '\\' || c == 0) return false;
    else out.push_back('?');
  }
  return true;
}
struct Dir { uint32_t parent, sibling, child_dir, child_file, name_len; std::string name; };
struct File { uint32_t parent, sibling, name_len; uint64_t data_off, size; std::string name; };
bool getDir(int fd, uint64_t base, uint64_t size, uint32_t off, Dir& d) {
  if (off == kNone || !range(off, 24, size)) return false;
  unsigned char b[24]; if (!readAt(fd, base + off, b, sizeof(b))) return false;
  d.parent=u32(b); d.sibling=u32(b+4); d.child_dir=u32(b+8); d.child_file=u32(b+12); d.name_len=u32(b+20);
  return nameAt(fd, base, size, off + 24, d.name_len, d.name) && range(off, 24ull + d.name_len, size);
}
bool getFile(int fd, uint64_t base, uint64_t size, uint32_t off, File& f) {
  if (off == kNone || !range(off, 32, size)) return false;
  unsigned char b[32]; if (!readAt(fd, base + off, b, sizeof(b))) return false;
  f.parent=u32(b); f.sibling=u32(b+4); f.data_off=u64(b+8); f.size=u64(b+16); f.name_len=u32(b+28);
  return nameAt(fd, base, size, off + 32, f.name_len, f.name) && range(off, 32ull + f.name_len, size);
}
}
bool inspectRomFs(int fd, RomFsInfo& info, std::string& error, size_t sample_limit) {
  info = {}; error.clear(); struct stat st{};
  if (fstat(fd, &st) || st.st_size < 0x50) { error = "File is too small or cannot be read."; return false; }
  info.file_size = static_cast<uint64_t>(st.st_size);
  unsigned char h[0x50]; if (!readAt(fd, 0, h, sizeof(h))) { error="Cannot read RomFS header."; return false; }
  const uint64_t header=u64(h), dh=u64(h+8), dhs=u64(h+16), dm=u64(h+24), dms=u64(h+32), fh=u64(h+40), fhs=u64(h+48), fm=u64(h+56), fms=u64(h+64), data=u64(h+72);
  if (header < 0x50 || header > info.file_size || !range(dh,dhs,info.file_size) || !range(dm,dms,info.file_size) || !range(fh,fhs,info.file_size) || !range(fm,fms,info.file_size) || data > info.file_size) {
    error="Header contains an out-of-range section."; return false;
  }
  info.dir_meta_offset=dm; info.dir_meta_size=dms; info.file_meta_offset=fm; info.file_meta_size=fms; info.file_data_offset=data;
  Dir root{}; if (!getDir(fd, dm, dms, 0, root) || root.name_len != 0) { error="Root directory metadata is invalid."; return false; }
  std::set<uint32_t> seen_dirs, seen_files;
  struct Pending { uint32_t off; std::string path; };
  std::vector<Pending> todo{{0, ""}};
  while (!todo.empty()) {
    Pending cur=std::move(todo.back()); todo.pop_back();
    if (!seen_dirs.insert(cur.off).second) { error="Directory metadata contains a cycle or duplicate link."; return false; }
    Dir d{}; if (!getDir(fd, dm, dms, cur.off, d)) { error="Invalid directory metadata entry."; return false; }
    ++info.directories;
    if (info.sample.size() < sample_limit) info.sample.push_back({cur.path.empty()?"/":cur.path,true,0});
    uint32_t child=d.child_file; uint32_t local=0;
    while (child != kNone) {
      if (++local > kMaxEntries || !seen_files.insert(child).second) { error="File metadata contains a cycle or duplicate link."; return false; }
      File f{}; if (!getFile(fd, fm, fms, child, f) || f.parent != cur.off) { error="Invalid file metadata entry or parent link."; return false; }
      if (f.data_off > std::numeric_limits<uint64_t>::max() - data || !range(data + f.data_off, f.size, info.file_size)) { error="File payload range exceeds RomFS image."; return false; }
      std::string path = cur.path.empty() ? f.name : cur.path + "/" + f.name;
      ++info.files; if (info.sample.size() < sample_limit) info.sample.push_back({path,false,f.size});
      child=f.sibling;
      if (info.files > kMaxEntries) { error="RomFS file count exceeds safety limit."; return false; }
    }
    child=d.child_dir; local=0;
    while (child != kNone) {
      if (++local > kMaxEntries || seen_dirs.count(child)) { error="Directory metadata contains a cycle or duplicate link."; return false; }
      Dir sub{}; if (!getDir(fd, dm, dms, child, sub) || sub.parent != cur.off) { error="Invalid child directory metadata entry or parent link."; return false; }
      std::string path = cur.path.empty() ? sub.name : cur.path + "/" + sub.name;
      todo.push_back({child,std::move(path)}); child=sub.sibling;
      if (todo.size() + seen_dirs.size() > kMaxEntries) { error="RomFS directory count exceeds safety limit."; return false; }
    }
  }
  return true;
}
}
