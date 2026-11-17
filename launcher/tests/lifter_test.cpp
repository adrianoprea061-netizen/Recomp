#include "../app/src/main/cpp/a64_lifter.h"
#include <cassert>
#include <cstdio>
#include <iostream>

int main() {
    // 1. Verify integer arithmetic + conditional branch + return
    // ADD X0, X0, X1  -> 0x8B010000
    auto addInsn = recomp::liftA64Instruction(0x8B010000u, 0x08000000ull);
    assert(addInsn.kind == recomp::LiftedInsn::Kind::Seq);
    assert(addInsn.lines.size() == 1);
    std::cout << "ADD X0, X0, X1 -> " << addInsn.lines[0] << "\n";

    // 2. Verify scalar FP FMUL S0, S1, S2 -> 0x1E220820
    auto fmulInsn = recomp::liftA64Instruction(0x1E220820u, 0x08000004ull);
    assert(fmulInsn.kind == recomp::LiftedInsn::Kind::Seq);
    std::cout << "FMUL S0, S1, S2 -> " << fmulInsn.lines[0] << "\n";

    // 3. Verify NEON vector FADD V0.4S, V1.4S, V2.4S -> 0x4E22D420
    auto vfaddInsn = recomp::liftA64Instruction(0x4E22D420u, 0x08000008ull);
    assert(vfaddInsn.kind == recomp::LiftedInsn::Kind::Seq);
    std::cout << "FADD V0.4S, V1.4S, V2.4S -> " << vfaddInsn.lines[0] << "\n";

    // 4. Verify LSE LDADDAL X1, X0, [X2] -> 0xF8E10040
    auto ldaddInsn = recomp::liftA64Instruction(0xF8E10040u, 0x0800000Cull);
    assert(ldaddInsn.kind == recomp::LiftedInsn::Kind::Seq);
    std::cout << "LDADDAL X1, X0, [X2] -> " << ldaddInsn.lines[0] << "\n";

    // 5. Verify RET -> 0xD65F03C0
    auto retInsn = recomp::liftA64Instruction(0xD65F03C0u, 0x08000010ull);
    assert(retInsn.kind == recomp::LiftedInsn::Kind::Ret);

    std::cout << "All AArch64->C++ lifter unit checks passed.\n";
    return 0;
}
