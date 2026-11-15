#include "ir.h"

namespace recomp {

static bool validate(const Program& p, const HleTable& hle) {
  for (const Inst& i : p) {
    if (i.dst >= 32 || i.a >= 32 || i.b >= 32) return false;
    switch (i.op) {
      case Op::Br: case Op::BrZ: case Op::BrNz:
        if (i.imm < 0 || (uint64_t)i.imm >= p.size()) return false;
        break;
      case Op::Hle:
        if (i.imm < 0 || (uint64_t)i.imm >= hle.fns.size()) return false;
        break;
      default: break;
    }
  }
  return true;
}

Status run(const Program& prog, Cpu& cpu, Memory& mem, const HleTable& hle,
           uint64_t maxSteps, uint64_t* stepsOut) {
  if (!validate(prog, hle)) return Status::BadProgram;
  uint64_t* x = cpu.x;
  size_t pc = 0;
  uint64_t steps = 0;
  auto done = [&](Status s) { if (stepsOut) *stepsOut = steps; return s; };

  while (pc < prog.size()) {
    if (steps++ >= maxSteps) return done(Status::StepLimit);
    const Inst& i = prog[pc];
    switch (i.op) {
      case Op::Imm: x[i.dst] = (uint64_t)i.imm; break;
      case Op::Mov: x[i.dst] = x[i.a]; break;
      case Op::Add: x[i.dst] = x[i.a] + x[i.b]; break;
      case Op::Sub: x[i.dst] = x[i.a] - x[i.b]; break;
      case Op::And: x[i.dst] = x[i.a] & x[i.b]; break;
      case Op::Or:  x[i.dst] = x[i.a] | x[i.b]; break;
      case Op::Xor: x[i.dst] = x[i.a] ^ x[i.b]; break;
      case Op::Shl: x[i.dst] = x[i.a] << (x[i.b] & 63); break;
      case Op::Shr: x[i.dst] = x[i.a] >> (x[i.b] & 63); break;
      case Op::Load32: {
        uint32_t v;
        if (!mem.read(x[i.a] + (uint64_t)i.imm, &v, 4)) return done(Status::Fault);
        x[i.dst] = v; break;
      }
      case Op::Load64: {
        uint64_t v;
        if (!mem.read(x[i.a] + (uint64_t)i.imm, &v, 8)) return done(Status::Fault);
        x[i.dst] = v; break;
      }
      case Op::Store32: {
        uint32_t v = (uint32_t)x[i.b];
        if (!mem.write(x[i.a] + (uint64_t)i.imm, &v, 4)) return done(Status::Fault);
        break;
      }
      case Op::Store64: {
        uint64_t v = x[i.b];
        if (!mem.write(x[i.a] + (uint64_t)i.imm, &v, 8)) return done(Status::Fault);
        break;
      }
      case Op::Br: pc = (size_t)i.imm; continue;
      case Op::BrZ:  if (x[i.a] == 0) { pc = (size_t)i.imm; continue; } break;
      case Op::BrNz: if (x[i.a] != 0) { pc = (size_t)i.imm; continue; } break;
      case Op::Hle:
        if (!hle.fns[(size_t)i.imm](cpu, mem)) return done(Status::Fault);
        break;
      case Op::Ret: return done(Status::Ok);
    }
    ++pc;
  }
  return done(Status::Fault);  // fell off the end without Ret
}

}  // namespace recomp
