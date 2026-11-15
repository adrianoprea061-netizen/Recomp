#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace recomp {
struct Hfs0Entry { std::string name; uint64_t offset; uint64_t size; };
bool parseHfs0(int fd, uint64_t base, uint64_t limit, std::vector<Hfs0Entry>& out, std::string& err);
bool inspectXci(int fd, std::string& report, std::string& err);
}
