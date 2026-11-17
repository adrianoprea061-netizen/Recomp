#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace recomp {

struct LiftProgress {
    int percent = 0;
    std::string message;
};

// Return true to continue, false to cancel cooperatively.
using LiftProgressFn = std::function<bool(int percent, const std::string& message)>;

struct LiftResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    std::string buildIdHex;
    uint64_t baseAddr = 0x08000000ull;
    size_t imageBytes = 0;
    size_t functionCount = 0;
    size_t instructionCount = 0;
    size_t liftedCount = 0;
    size_t unimplCount = 0;
    size_t chunkFileCount = 0;
    std::map<std::string, uint64_t> unimplHistogram;
};

struct LiftedInsn {
    enum class Kind { Seq, Unimpl, B, Cb, Bl, Br, Ret };
    Kind kind = Kind::Seq;
    std::vector<std::string> lines;
    std::string cond;
    uint64_t target = 0;
    int reg = 0;
    std::string mn;
};

// Unpacks NSO0 (LZ4 segments), applies MOD0 ELF relocations, discovers function entry points
// (.eh_frame_hdr + RELATIVE/ABS64 text pointers + BL targets + tail-call B targets),
// and emits C++ source chunks (part_0000.cpp .. part_NNNN.cpp), functions.h, table.cpp,
// imports.txt, and image.bin directly on-device.
LiftResult liftNsoToCppProject(
    const std::string& nsoPath,
    const std::string& outDir,
    uint64_t baseAddr,
    int funcsPerFile,
    const LiftProgressFn& progress
);

// Single-instruction AArch64 -> C++ decoder (integer + scalar FP + SIMD/NEON + atomics/system)
LiftedInsn liftA64Instruction(uint32_t word, uint64_t pc);

} // namespace recomp
