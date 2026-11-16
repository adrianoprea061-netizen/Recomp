#include "nso_analyzer.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace recomp {
namespace {
uint32_t u32(const std::vector<uint8_t>& b, size_t p) {
  if (p + 4 > b.size()) throw std::runtime_error("truncated NSO header");
  return uint32_t(b[p]) | (uint32_t(b[p+1])<<8) | (uint32_t(b[p+2])<<16) | (uint32_t(b[p+3])<<24);
}
struct Segment { uint32_t file=0, mem=0, size=0, packed=0; };
std::vector<uint8_t> readSegment(const std::vector<uint8_t>& file, const Segment& s, bool compressed) {
  const uint32_t n = compressed ? s.packed : s.size;
  if (uint64_t(s.file) + n > file.size()) throw std::runtime_error("segment extends beyond file");
  if (!compressed) return std::vector<uint8_t>(file.begin()+s.file, file.begin()+s.file+n);
  std::vector<uint8_t> out; out.reserve(s.size); size_t p=s.file, end=p+n;
  while (p<end) {
    uint8_t token=file[p++]; size_t literals=token>>4;
    if (literals==15) { uint8_t x; do { if(p>=end) throw std::runtime_error("bad LZ4 literal length"); x=file[p++]; literals+=x; } while(x==255); }
    if (p+literals>end) throw std::runtime_error("bad LZ4 literals");
    out.insert(out.end(),file.begin()+p,file.begin()+p+literals); p+=literals;
    if (p==end) break;
    if (p+2>end) throw std::runtime_error("bad LZ4 offset");
    size_t off=size_t(file[p]) | (size_t(file[p+1])<<8); p+=2;
    if (!off || off>out.size()) throw std::runtime_error("invalid LZ4 back-reference");
    size_t match=(token&15)+4;
    if ((token&15)==15) { uint8_t x; do { if(p>=end) throw std::runtime_error("bad LZ4 match length"); x=file[p++]; match+=x; } while(x==255); }
    for(size_t i=0;i<match;i++) out.push_back(out[out.size()-off]);
    if(out.size()>s.size) throw std::runtime_error("LZ4 output exceeds declared segment size");
  }
  if(out.size()!=s.size) throw std::runtime_error("LZ4 output size does not match NSO header");
  return out;
}
const char* classify(uint32_t w) {
  if (w==0xD65F03C0u) return "RET";
  if ((w&0x7C000000u)==0x14000000u) return (w&0x80000000u)?"BL":"B";
  if ((w&0x7E000000u)==0x34000000u) return "CBZ_CBNZ";
  if ((w&0x1F000000u)==0x11000000u) return "ADD_SUB_IMMEDIATE";
  if ((w&0x1F200000u)==0x0B000000u) return "ADD_SUB_REGISTER";
  if ((w&0x1F800000u)==0x12800000u) return "MOV_WIDE";
  if ((w&0x3B000000u)==0x39000000u) return "LOAD_STORE_UNSIGNED";
  if ((w&0x3B000000u)==0x18000000u) return "LITERAL_LOAD";
  if ((w&0x1F000000u)==0x0A000000u) return "LOGICAL_REGISTER";
  if ((w&0x1E000000u)==0x1A000000u) return "DATA_PROCESS_1_SOURCE";
  if ((w&0x1E000000u)==0x1A000000u) return "DATA_PROCESS_1_SOURCE";
  if ((w&0x1C000000u)==0x14000000u) return "BRANCH_SYSTEM";
  if ((w&0x0E000000u)==0x0A000000u) return "DATA_PROCESS_REGISTER";
  return "OTHER_OR_UNSUPPORTED";
}
}
std::string analyzeNsoFile(const std::string& path) {
  try {
    std::ifstream f(path, std::ios::binary);
    if(!f) return "NSO analysis failed: cannot open staged executable.";
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)),{});
    if(b.size()<0x70 || std::memcmp(b.data(),"NSO0",4)!=0) return "NSO analysis failed: missing NSO0 header or truncated file.";
    uint32_t flags=u32(b,0x0C);
    std::array<Segment,3> seg{};
    for(size_t i=0;i<3;i++) { size_t p=0x10+i*0x10; seg[i]={u32(b,p),u32(b,p+4),u32(b,p+8),u32(b,0x60+i*4)}; }
    auto text=readSegment(b,seg[0],(flags&1)!=0);
    auto ro=readSegment(b,seg[1],(flags&2)!=0);
    auto data=readSegment(b,seg[2],(flags&4)!=0);
    if(text.size()%4) return "NSO analysis failed: text segment is not 4-byte aligned.";
    std::map<std::string,uint64_t> counts;
    for(size_t p=0;p<text.size();p+=4) {
      uint32_t w=uint32_t(text[p])|(uint32_t(text[p+1])<<8)|(uint32_t(text[p+2])<<16)|(uint32_t(text[p+3])<<24);
      ++counts[classify(w)];
    }
    std::ostringstream o;
    o << "NSO EXECUTABLE ANALYSIS\n" << "File bytes: " << b.size() << "\n"
      << "Build ID: ";
    if(b.size()>=0x60) for(size_t i=0x40;i<0x60;i++) o<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(b[i]);
    o << std::dec << "\nCompression flags: 0x" << std::hex << flags << std::dec << "\n"
      << "Text: file+0x" << std::hex << seg[0].file << ", memory+0x" << seg[0].mem << std::dec << ", " << text.size() << " bytes\n"
      << "RO: " << ro.size() << " bytes | DATA: " << data.size() << " bytes\n"
      << "Text instructions scanned: " << text.size()/4 << "\n\nInstruction families (heuristic classification):\n";
    for(const auto& kv:counts) o << "  " << kv.first << ": " << kv.second << "\n";
    o << "\nSTATUS: analysis only. This pass does not discover reliable function boundaries, lift instructions to C++, compile native code, or execute the game. Family counts are approximate and are not a compatibility score.\n";
    return o.str();
  } catch(const std::exception& e) { return std::string("NSO analysis failed: ")+e.what(); }
}
}
