#pragma once
// Minimal register IR + interpreter. This is the correctness baseline that a
// later JIT must match instruction-for-instruction.
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace recomp {

enum class Op : uint8_t {
  Imm, Mov, Add, Sub, And, Or, Xor, Shl, Shr,
  Load32, Load64, Store32, Store64,   // addr = x[a] + imm ; Load -> x[dst], Store <- x[b]
  Br, BrZ, BrNz,                      // imm = target instruction index
  Hle,                                // imm = service id, args/result in x0..x7
  Ret
};

struct Inst {
  Op op = Op::Ret;
  uint8_t dst = 0, a = 0, b = 0;
  int64_t imm = 0;
};

inline Inst mk(Op op, uint8_t dst = 0, uint8_t a = 0, uint8_t b = 0, int64_t imm = 0) {
  Inst i; i.op = op; i.dst = dst; i.a = a; i.b = b; i.imm = imm; return i;
}

using Program = std::vector<Inst>;

struct Cpu { uint64_t x[32] = {}; };

struct Memory {
  std::vector<uint8_t> bytes;
  explicit Memory(size_t n = 0) : bytes(n) {}
  bool read(uint64_t addr, void* dst, size_t n) const {
    if (addr > bytes.size() || n > bytes.size() - addr) return false;
    std::memcpy(dst, bytes.data() + addr, n);
    return true;
  }
  bool write(uint64_t addr, const void* src, size_t n) {
    if (addr > bytes.size() || n > bytes.size() - addr) return false;
    std::memcpy(bytes.data() + addr, src, n);
    return true;
  }
};

using HleFn = std::function<bool(Cpu&, Memory&)>;
struct HleTable { std::vector<HleFn> fns; };

enum class Status { Ok, Fault, StepLimit, BadProgram };

Status run(const Program& prog, Cpu& cpu, Memory& mem, const HleTable& hle,
           uint64_t maxSteps, uint64_t* stepsOut = nullptr);

}  // namespace recomp
