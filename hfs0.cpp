#include "hfs0.h"
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>

namespace recomp {
namespace {
bool readExact(int fd, void* dst, size_t n, uint64_t off) {
  auto* p = static_cast<uint8_t*>(dst);
  while (n) {
    ssize_t r = pread(fd, p, n, static_cast<off_t>(off));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    p += r; n -= static_cast<size_t>(r); off += static_cast<uint64_t>(r);
  }
  return true;
}
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1])<<8) | (uint32_t(p[2])<<16) | (uint32_t(p[3])<<24); }
uint64_t u64(const uint8_t* p) { return uint64_t(u32(p)) | (uint64_t(u32(p+4))<<32); }
}

bool parseHfs0(int fd, uint64_t base, uint64_t limit, std::vector<Hfs0Entry>& out, std::string& err) {
  out.clear();
  uint8_t h[16];
  if (!readExact(fd,h,sizeof h,base)) { err="truncated HFS0 header"; return false; }
  if (std::memcmp(h,"HFS0",4)!=0) { err="HFS0 signature not found at expected offset"; return false; }
  uint32_t count=u32(h+4), stringsSize=u32(h+8);
  if (count>100000 || stringsSize>(64u<<20)) { err="implausible HFS0 directory dimensions"; return false; }
  uint64_t tableBytes=uint64_t(count)*0x40;
  if (base>limit || 16+tableBytes>limit-base || stringsSize>limit-base-16-tableBytes) { err="HFS0 metadata exceeds partition bounds"; return false; }
  std::vector<uint8_t> table(static_cast<size_t>(tableBytes)), strings(stringsSize);
  if (tableBytes && !readExact(fd,table.data(),table.size(),base+16)) { err="truncated HFS0 entry table"; return false; }
  if (stringsSize && !readExact(fd,strings.data(),strings.size(),base+16+tableBytes)) { err="truncated HFS0 string table"; return false; }
  uint64_t dataStart=base+16+tableBytes+stringsSize;
  for(uint32_t i=0;i<count;i++) {
    const uint8_t* e=table.data()+size_t(i)*0x40;
    uint64_t off=u64(e), size=u64(e+8); uint32_t nameOff=u32(e+0x28);
    if(nameOff>=stringsSize) { err="HFS0 entry has invalid name offset"; return false; }
    const void* z=std::memchr(strings.data()+nameOff,0,stringsSize-nameOff);
    if(!z) { err="HFS0 entry name is unterminated"; return false; }
    uint64_t dataBytes=limit-dataStart;
    if(off>dataBytes || size>dataBytes-off) { err="HFS0 entry exceeds partition bounds"; return false; }
    out.push_back({std::string(reinterpret_cast<const char*>(strings.data()+nameOff)),dataStart+off,size});
  }
  return true;
}

bool inspectXci(int fd, std::string& report, std::string& err) {
  struct stat st{};
  if(fstat(fd,&st)!=0 || st.st_size<0) { err="cannot determine XCI size"; return false; }
  uint64_t size=static_cast<uint64_t>(st.st_size);
  uint8_t sig[4];
  if(size<0xF010 || !readExact(fd,sig,4,0x100) || std::memcmp(sig,"HEAD",4)!=0) { err="XCI HEAD signature not found"; return false; }
  std::vector<Hfs0Entry> parts;
  if(!parseHfs0(fd,0xF000,size,parts,err)) return false;
  report="XCI header: valid HEAD signature\nRoot partition: HFS0\nPartitions: "+std::to_string(parts.size())+"\n";
  for(const auto& p:parts) {
    report += "\n["+p.name+"]\nOffset: "+std::to_string(p.offset)+"\nSize: "+std::to_string(p.size)+" bytes\n";
    if(p.name=="secure") {
      std::vector<Hfs0Entry> contents; std::string nested;
      if(parseHfs0(fd,p.offset,p.offset+p.size,contents,nested)) {
        report += "Secure partition directory entries: "+std::to_string(contents.size())+"\n";
        size_t shown=0;
        for(const auto& e:contents) { if(shown++==40) { report += "... remaining entries omitted\n"; break; } report += "  "+e.name+"  ("+std::to_string(e.size)+" bytes)\n"; }
      } else report += "Secure partition listing unavailable: "+nested+"\n";
    }
  }
  report += "\nMetadata only: NCA payloads remain opaque; no keys were read and no protected content was decrypted.";
  return true;
}
}
