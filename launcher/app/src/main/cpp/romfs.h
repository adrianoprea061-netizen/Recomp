#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace recomp {
struct RomFsEntry {
  std::string path;
  bool directory = false;
  uint64_t size = 0;
};
struct RomFsInfo {
  uint64_t file_size = 0;
  uint64_t dir_meta_offset = 0, dir_meta_size = 0;
  uint64_t file_meta_offset = 0, file_meta_size = 0;
  uint64_t file_data_offset = 0;
  uint32_t directories = 0, files = 0;
  std::vector<RomFsEntry> sample;
};
// Read-only RomFS metadata walker. Does not extract or decrypt content.
bool inspectRomFs(int fd, RomFsInfo& info, std::string& error, size_t sample_limit = 80);
}
