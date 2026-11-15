#include "selftest.h"
#include "ir.h"

namespace recomp {

std::string runSelfTests(bool* allPassed) {
  std::string out; bool ok = true;
  auto check = [&](const char* name, bool pass) {
    out += std::string(pass ? "PASS " : "FAIL ") + name + "\n"; ok = ok && pass;
  };
  HleTable hle;
  hle.fns.push_back([](Cpu& c, Memory&) { c.x[0] = 42; return true; });

  { // sum 1..10 via loop
    Program p = { mk(Op::Imm,0,0,0,0), mk(Op::Imm,1,0,0,10), mk(Op::Imm,2,0,0,1),
                  mk(Op::Add,0,0,1), mk(Op::Sub,1,1,2), mk(Op::BrNz,0,1,0,3), mk(Op::Ret) };
    Cpu c; Memory m(16); uint64_t steps = 0;
    Status s = run(p, c, m, hle, 1000, &steps);
    check("loop sum 1..10 == 55", s == Status::Ok && c.x[0] == 55);
  }
  { // store/load roundtrip
    Program p = { mk(Op::Imm,3,0,0,0x10), mk(Op::Imm,4,0,0,0xDEADBEEF),
                  mk(Op::Store32,0,3,4,0), mk(Op::Load32,5,3,0,0), mk(Op::Ret) };
    Cpu c; Memory m(64);
    check("store32/load32 roundtrip", run(p, c, m, hle, 100) == Status::Ok && c.x[5] == 0xDEADBEEFu);
  }
  { // out-of-bounds access faults (no crash)
    Program p = { mk(Op::Imm,1,0,0,1000), mk(Op::Load64,2,1,0,0), mk(Op::Ret) };
    Cpu c; Memory m(64);
    check("OOB load faults", run(p, c, m, hle, 100) == Status::Fault);
  }
  { // HLE call
    Program p = { mk(Op::Hle,0,0,0,0), mk(Op::Ret) };
    Cpu c; Memory m(8);
    check("HLE call sets x0=42", run(p, c, m, hle, 10) == Status::Ok && c.x[0] == 42);
  }
  { // step limit stops infinite loop
    Program p = { mk(Op::Br,0,0,0,0) };
    Cpu c; Memory m(8);
    check("step limit on infinite loop", run(p, c, m, hle, 500) == Status::StepLimit);
  }
  { // invalid program rejected
    Program p = { mk(Op::Br,0,0,0,99) };
    Cpu c; Memory m(8);
    check("bad branch target rejected", run(p, c, m, hle, 10) == Status::BadProgram);
  }
  if (allPassed) *allPassed = ok;
  return out;
}

}  // namespace recomp
