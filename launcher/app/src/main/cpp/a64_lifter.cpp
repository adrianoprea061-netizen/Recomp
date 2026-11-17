#include "a64_lifter.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>

namespace recomp {
namespace {

constexpr uint64_t kMask64 = ~0ull;

inline int64_t sx(uint64_t v, int bits) {
    uint64_t sign = 1ull << (bits - 1);
    return static_cast<int64_t>((v ^ sign) - sign);
}

inline uint64_t bitMask(int w) {
    if (w <= 0) return 0ull;
    if (w >= 64) return kMask64;
    return (1ull << w) - 1ull;
}

std::string hexU(uint64_t v, bool sf) {
    char buf[32];
    if (sf) {
        std::snprintf(buf, sizeof(buf), "0x%" PRIx64 "ull", v);
    } else {
        std::snprintf(buf, sizeof(buf), "0x%xu", static_cast<uint32_t>(v));
    }
    return buf;
}

std::string hexAddr(uint64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%" PRIx64 "ull", v);
    return buf;
}

std::string regR(int n, bool sf, bool sp = false) {
    if (n == 31) {
        if (sp) return sf ? "c.sp" : "(uint32_t)c.sp";
        return sf ? "0ull" : "0u";
    }
    return sf ? ("c.x[" + std::to_string(n) + "]")
              : ("(uint32_t)c.x[" + std::to_string(n) + "]");
}

std::string regW(int n, bool sf, const std::string& expr, bool sp = false) {
    if (n == 31 && !sp) {
        return "(void)(" + expr + ");";
    }
    std::string target = (n == 31) ? "c.sp" : ("c.x[" + std::to_string(n) + "]");
    if (sf) return target + " = " + expr + ";";
    return target + " = (uint32_t)(" + expr + ");";
}

std::string baseReg(int rn) {
    return (rn == 31) ? "c.sp" : ("c.x[" + std::to_string(rn) + "]");
}

LiftedInsn makeSeq(std::initializer_list<std::string> stmts, const std::string& mn = "") {
    LiftedInsn out;
    out.kind = LiftedInsn::Kind::Seq;
    out.mn = mn;
    std::string line = "{";
    for (const auto& s : stmts) {
        if (!s.empty()) {
            line += " ";
            line += s;
        }
    }
    line += " }";
    if (line != "{ }") out.lines.push_back(std::move(line));
    return out;
}

LiftedInsn makeSeqVec(const std::vector<std::string>& stmts, const std::string& mn = "") {
    LiftedInsn out;
    out.kind = LiftedInsn::Kind::Seq;
    out.mn = mn;
    std::string line = "{";
    for (const auto& s : stmts) {
        if (!s.empty()) {
            line += " ";
            line += s;
        }
    }
    line += " }";
    if (line != "{ }") out.lines.push_back(std::move(line));
    return out;
}

LiftedInsn makeUnimpl(uint32_t w, uint64_t pc, const std::string& mn = "unimpl") {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "RT_UNIMPL(c, 0x%" PRIx64 "ull, 0x%08xu);", pc, w);
    LiftedInsn out;
    out.kind = LiftedInsn::Kind::Unimpl;
    out.mn = mn;
    out.lines.push_back(buf);
    return out;
}

std::string shiftedExpr(const std::string& v, bool sf, uint32_t typ, uint32_t amt) {
    if (amt == 0) return v;
    if (typ == 0) return "(" + v + " << " + std::to_string(amt) + ")";
    if (typ == 1) return "(" + v + " >> " + std::to_string(amt) + ")";
    if (typ == 2) {
        return sf ? ("((uint64_t)((int64_t)" + v + " >> " + std::to_string(amt) + "))")
                  : ("((uint32_t)((int32_t)" + v + " >> " + std::to_string(amt) + "))");
    }
    return std::string(sf ? "rt_ror64(" : "rt_ror32(") + v + ", " + std::to_string(amt) + ")";
}

std::string extendExpr(int rm, uint32_t opt, uint32_t sh) {
    std::string v = regR(rm, true);
    std::string e;
    switch (opt & 7) {
        case 0: e = "(uint64_t)(uint8_t)" + v; break;
        case 1: e = "(uint64_t)(uint16_t)" + v; break;
        case 2: e = "(uint64_t)(uint32_t)" + v; break;
        case 3: e = v; break;
        case 4: e = "(uint64_t)(int64_t)(int8_t)" + v; break;
        case 5: e = "(uint64_t)(int64_t)(int16_t)" + v; break;
        case 6: e = "(uint64_t)(int64_t)(int32_t)" + v; break;
        default: e = v; break;
    }
    return sh ? ("(" + e + " << " + std::to_string(sh) + ")") : ("(" + e + ")");
}

bool decodeBitmaskImm(uint32_t n, uint32_t imms, uint32_t immr, int ds, uint64_t& outMask) {
    uint32_t comb = (n << 6) | (~imms & 0x3Fu);
    if (comb == 0) return false;
    int length = 31 - __builtin_clz(comb);
    if (length < 1) return false;
    int esize = 1 << length;
    if (esize > ds) return false;
    uint32_t lv = static_cast<uint32_t>(esize - 1);
    uint32_t S = imms & lv;
    uint32_t Rr = immr & lv;
    if (S == lv) return false;
    uint64_t welem = bitMask(static_cast<int>(S + 1));
    uint64_t elem = Rr ? (((welem >> Rr) | (welem << (esize - Rr))) & bitMask(esize)) : welem;
    uint64_t res = 0;
    for (int i = 0; i < ds; i += esize) {
        res |= (elem << i);
    }
    outMask = res;
    return true;
}

std::string emitAdds(bool sf, const std::string& a, const std::string& b, bool sub, bool S, int rd, bool spDest = false) {
    if (S) {
        std::string fn = sf ? "rt_adds64(c, " : "rt_adds32(c, ";
        std::string rhs = sub ? ("~(" + b + ")") : b;
        std::string e = fn + a + ", " + rhs + ", " + (sub ? "1" : "0") + ")";
        return regW(rd, sf, e);
    }
    return regW(rd, sf, a + (sub ? " - " : " + ") + b, spDest);
}

uint64_t vfpExpandImm(uint32_t imm8, bool isDouble) {
    uint64_t sign = (imm8 >> 7) & 1u;
    uint64_t b6 = (imm8 >> 6) & 1u;
    uint64_t low = imm8 & 0x3Fu;
    if (isDouble) {
        return (sign << 63) | ((b6 ^ 1ull) << 62) | ((b6 ? 0xFFull : 0ull) << 54) | (low << 48);
    }
    return (sign << 31) | ((b6 ^ 1ull) << 30) | ((b6 ? 0x1Full : 0ull) << 25) | (low << 19);
}

// ------------------------------------------------------------------------------------------------
// Scalar FP + SIMD&FP Load/Store + Advanced SIMD (NEON) Decoder (mirrors a64fp.py)
// ------------------------------------------------------------------------------------------------
bool tryLiftScalarFp(uint32_t w, uint64_t pc, int rd, int rn, int rm, LiftedInsn& out) {
    uint32_t typ = (w >> 22) & 3u;
    bool sf = (w >> 31) != 0;
    const char* FT[2] = {"float", "double"};

    // 3-source: fmadd / fmsub / fnmadd / fnmsub
    if ((w & 0xFF000000u) == 0x1F000000u) {
        if (typ > 1) { out = makeUnimpl(w, pc, "fp16"); return true; }
        const char* T = FT[typ];
        uint32_t o1 = (w >> 21) & 1u, o0 = (w >> 15) & 1u, ra = (w >> 10) & 31u;
        std::string a = std::string("rt_vget<") + T + ">(c," + std::to_string(ra) + ")";
        std::string n = std::string("rt_vget<") + T + ">(c," + std::to_string(rn) + ")";
        std::string m = std::string("rt_vget<") + T + ">(c," + std::to_string(rm) + ")";
        std::string e;
        const char* mn = "fmadd";
        if (o1 == 0 && o0 == 0) { e = "std::fma(" + n + ", " + m + ", " + a + ")"; mn = "fmadd"; }
        else if (o1 == 0 && o0 == 1) { e = "std::fma(-" + n + ", " + m + ", " + a + ")"; mn = "fmsub"; }
        else if (o1 == 1 && o0 == 0) { e = "std::fma(-" + n + ", " + m + ", -" + a + ")"; mn = "fnmadd"; }
        else { e = "std::fma(" + n + ", " + m + ", -" + a + ")"; mn = "fnmsub"; }
        out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + "," + e + ");"}, mn);
        return true;
    }

    if ((w & 0x7F000000u) != 0x1E000000u) return false;

    // Fixed-point <-> FP conversions
    if (((w >> 21) & 1u) == 0) {
        uint32_t rmode = (w >> 19) & 3u, opc = (w >> 16) & 7u;
        int fbits = 64 - static_cast<int>((w >> 10) & 63u);
        if (typ > 1 || (!sf && fbits > 32)) { out = makeUnimpl(w, pc, "fp_fixed"); return true; }
        const char* T = FT[typ];
        if (rmode == 0 && (opc == 2 || opc == 3)) {
            if (opc == 2) {
                std::string src = sf ? ("(int64_t)" + regR(rn, true))
                                     : ("(int64_t)(int32_t)" + regR(rn, false));
                out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")std::ldexp((double)(" + src + "), -" + std::to_string(fbits) + "));"}, "scvtf_fix");
            } else {
                out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")std::ldexp((double)" + regR(rn, sf) + ", -" + std::to_string(fbits) + "));"}, "ucvtf_fix");
            }
            return true;
        }
        if (rmode == 3 && (opc == 0 || opc == 1)) {
            std::string x = std::string("std::trunc(std::ldexp((double)rt_vget<") + T + ">(c," + std::to_string(rn) + "), " + std::to_string(fbits) + "))";
            const char* I = (opc == 0) ? (sf ? "int64_t" : "int32_t") : (sf ? "uint64_t" : "uint32_t");
            out = makeSeq({regW(rd, sf, std::string("(uint64_t)rt_f2i<") + I + ">(" + x + ")")}, "fcvtz_fix");
            return true;
        }
        out = makeUnimpl(w, pc, "fp_fixed");
        return true;
    }

    uint32_t b1110 = (w >> 10) & 3u;
    if (b1110 == 0) {
        if (((w >> 10) & 0x3Fu) == 0) { // FP <-> integer
            uint32_t rmode = (w >> 19) & 3u, opc = (w >> 16) & 7u;
            if (typ == 3) { out = makeUnimpl(w, pc, "fp16"); return true; }
            if (typ == 2) {
                if (sf && rmode == 1 && opc == 6) {
                    out = makeSeq({regW(rd, true, "rt_vget<uint64_t>(c," + std::to_string(rn) + ",1)")}, "fmov_x_hi");
                    return true;
                }
                if (sf && rmode == 1 && opc == 7) {
                    out = makeSeq({"rt_vput<uint64_t>(c.vr[" + std::to_string(rd) + "],1," + regR(rn, true) + ");"}, "fmov_hi_x");
                    return true;
                }
                out = makeUnimpl(w, pc, "fp_int");
                return true;
            }
            const char* T = FT[typ];
            if (rmode == 0 && (opc == 2 || opc == 3)) {
                std::string s = (opc == 2)
                    ? (sf ? ("(int64_t)" + regR(rn, true)) : ("(int64_t)(int32_t)" + regR(rn, false)))
                    : (sf ? ("(uint64_t)" + regR(rn, true)) : ("(uint64_t)(uint32_t)" + regR(rn, false)));
                out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")(" + s + "));"}, opc == 2 ? "scvtf" : "ucvtf");
                return true;
            }
            if ((opc == 0 || opc == 1 || opc == 4 || opc == 5) && (rmode == 0 || opc < 2)) {
                const char* mode = (opc >= 4) ? "RT_RM_A"
                    : (rmode == 0 ? "RT_RM_N" : rmode == 1 ? "RT_RM_P" : rmode == 2 ? "RT_RM_M" : "RT_RM_Z");
                bool isSigned = (opc == 0 || opc == 4);
                const char* I = isSigned ? (sf ? "int64_t" : "int32_t") : (sf ? "uint64_t" : "uint32_t");
                std::string x = std::string("rt_round((double)rt_vget<") + T + ">(c," + std::to_string(rn) + "), " + mode + ")";
                out = makeSeq({regW(rd, sf, std::string("(uint64_t)rt_f2i<") + I + ">(" + x + ")")}, "fcvt_int");
                return true;
            }
            if (rmode == 0 && opc == 6 && typ == (sf ? 1u : 0u)) {
                const char* U = sf ? "uint64_t" : "uint32_t";
                out = makeSeq({regW(rd, sf, std::string("rt_vget<") + U + ">(c," + std::to_string(rn) + ")")}, "fmov_x");
                return true;
            }
            if (rmode == 0 && opc == 7 && typ == (sf ? 1u : 0u)) {
                const char* U = sf ? "uint64_t" : "uint32_t";
                out = makeSeq({std::string("rt_fset<") + U + ">(c," + std::to_string(rd) + ",(" + U + ")" + regR(rn, sf) + ");"}, "fmov_f");
                return true;
            }
            out = makeUnimpl(w, pc, "fp_int");
            return true;
        }
        if (((w >> 10) & 0x1Fu) == 0x10) { // 1-source FP
            uint32_t op = (w >> 15) & 0x3Fu;
            if (typ == 3) { out = makeUnimpl(w, pc, "fp16"); return true; }
            const char* T = FT[typ];
            std::string x = std::string("rt_vget<") + T + ">(c," + std::to_string(rn) + ")";
            if (op == 0) { out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + "," + x + ");"}, "fmov"); return true; }
            if (op == 1) { out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",std::fabs(" + x + "));"}, "fabs"); return true; }
            if (op == 2) { out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",-" + x + ");"}, "fneg"); return true; }
            if (op == 3) { out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",std::sqrt(" + x + "));"}, "fsqrt"); return true; }
            if (op == 4 || op == 5) {
                const char* dst = (op == 4) ? "float" : "double";
                if (typ > 1 || std::strcmp(FT[typ], dst) == 0) { out = makeUnimpl(w, pc, "fcvt"); return true; }
                out = makeSeq({std::string("rt_fset<") + dst + ">(c," + std::to_string(rd) + ",(" + dst + ")" + x + ");"}, "fcvt");
                return true;
            }
            if (op >= 8 && op <= 15 && op != 13) {
                const char* m = (op == 9) ? "RT_RM_P" : (op == 10) ? "RT_RM_M" : (op == 11) ? "RT_RM_Z" : (op == 12) ? "RT_RM_A" : "RT_RM_N";
                out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")rt_round((double)" + x + ", " + m + "));"}, "frint");
                return true;
            }
            out = makeUnimpl(w, pc, "fp1");
            return true;
        }
        if (((w >> 10) & 0xFu) == 8 && ((w >> 14) & 3u) == 0) { // FCMP / FCMPE
            if (typ > 1) { out = makeUnimpl(w, pc, "fp16"); return true; }
            const char* T = FT[typ];
            std::string b = ((w >> 3) & 1u) ? (std::string("(") + T + ")0") : (std::string("rt_vget<") + T + ">(c," + std::to_string(rm) + ")");
            out = makeSeq({std::string("rt_fcmp<") + T + ">(c, rt_vget<" + T + ">(c," + std::to_string(rn) + "), " + b + ");"}, "fcmp");
            return true;
        }
        if (((w >> 10) & 7u) == 4 && ((w >> 5) & 31u) == 0) { // FMOV imm
            if (typ > 1) { out = makeUnimpl(w, pc, "fp16"); return true; }
            uint32_t imm8 = (w >> 13) & 0xFFu;
            uint64_t val = vfpExpandImm(imm8, typ == 1);
            out = makeSeq({std::string("rt_fset<") + (typ == 1 ? "uint64_t" : "uint32_t") + ">(c," + std::to_string(rd) + "," + hexU(val, typ == 1) + ");"}, "fmov_imm");
            return true;
        }
        out = makeUnimpl(w, pc, "fp_misc");
        return true;
    }

    if (typ > 1) { out = makeUnimpl(w, pc, "fp16"); return true; }
    const char* T = FT[typ];
    std::string a = std::string("rt_vget<") + T + ">(c," + std::to_string(rn) + ")";
    std::string b = std::string("rt_vget<") + T + ">(c," + std::to_string(rm) + ")";

    if (b1110 == 2) { // 2-source FP
        uint32_t op = (w >> 12) & 15u;
        std::string e;
        const char* mn = "fp2";
        switch (op) {
            case 0: e = a + " * " + b; mn = "fmul"; break;
            case 1: e = a + " / " + b; mn = "fdiv"; break;
            case 2: e = a + " + " + b; mn = "fadd"; break;
            case 3: e = a + " - " + b; mn = "fsub"; break;
            case 4: e = std::string("rt_fmax<") + T + ">(" + a + ", " + b + ")"; mn = "fmax"; break;
            case 5: e = std::string("rt_fmin<") + T + ">(" + a + ", " + b + ")"; mn = "fmin"; break;
            case 6: e = std::string("rt_fmaxnm<") + T + ">(" + a + ", " + b + ")"; mn = "fmaxnm"; break;
            case 7: e = std::string("rt_fminnm<") + T + ">(" + a + ", " + b + ")"; mn = "fminnm"; break;
            case 8: e = "-(" + a + " * " + b + ")"; mn = "fnmul"; break;
            default: out = makeUnimpl(w, pc, "fp2"); return true;
        }
        out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")(" + e + "));"}, mn);
        return true;
    }

    uint32_t cond = (w >> 12) & 15u;
    if (b1110 == 3) { // FCSEL
        out = makeSeq({std::string("rt_fset<") + T + ">(c," + std::to_string(rd) + ",rt_cond(c," + std::to_string(cond) + ") ? " + a + " : " + b + ");"}, "fcsel");
        return true;
    }
    uint32_t nzcv = w & 15u; // FCCMP / FCCMPE
    std::string fl = "c.n = " + std::to_string((nzcv >> 3) & 1u) +
                     "; c.z = " + std::to_string((nzcv >> 2) & 1u) +
                     "; c.c = " + std::to_string((nzcv >> 1) & 1u) +
                     "; c.v = " + std::to_string(nzcv & 1u) + ";";
    out = makeSeq({std::string("if (rt_cond(c,") + std::to_string(cond) + ")) rt_fcmp<" + T + ">(c, " + a + ", " + b + "); else { " + fl + " }"}, "fccmp");
    return true;
}

bool tryLiftFpLdSt(uint32_t w, uint64_t pc, int rd, int rn, int rm, LiftedInsn& out) {
    uint32_t g = (w >> 24) & 0x3Fu;
    if (g == 0x1Cu) { // LDR (literal), SIMD&FP
        uint32_t opc = w >> 30;
        if (opc == 3) { out = makeUnimpl(w, pc, "ldr_lit_simd"); return true; }
        uint64_t a = pc + static_cast<uint64_t>(sx((w >> 5) & 0x7FFFFu, 19) * 4);
        out = makeSeq({"rt_vld(c," + std::to_string(rd) + "," + hexAddr(a) + "," + std::to_string(4 << opc) + ");"}, "ldr_lit_simd");
        return true;
    }
    if (((w >> 27) & 7u) == 5 && ((w >> 26) & 1u) && !((w >> 25) & 1u)) { // LDP / STP SIMD&FP
        uint32_t opc = w >> 30, Lb = (w >> 22) & 1u, ptype = (w >> 23) & 7u;
        if (opc == 3) { out = makeUnimpl(w, pc, "ldp_simd"); return true; }
        int n = 4 << opc;
        int64_t off = sx((w >> 15) & 0x7Fu, 7) * n;
        int rt2 = (w >> 10) & 31;
        std::string base = baseReg(rn);
        std::string op = Lb
            ? ("rt_vld(c," + std::to_string(rd) + ",a," + std::to_string(n) + "); rt_vld(c," + std::to_string(rt2) + ",a+" + std::to_string(n) + "," + std::to_string(n) + ");")
            : ("rt_vst(c," + std::to_string(rd) + ",a," + std::to_string(n) + "); rt_vst(c," + std::to_string(rt2) + ",a+" + std::to_string(n) + "," + std::to_string(n) + ");");
        std::string o = hexU(static_cast<uint64_t>(off), true);
        if (ptype == 1) { out = makeSeq({"uint64_t a = " + base + ";", op, base + " = a + " + o + ";"}, "ldp_simd"); return true; }
        if (ptype == 3) { out = makeSeq({"uint64_t a = " + base + " + " + o + ";", base + " = a;", op}, "ldp_simd"); return true; }
        out = makeSeq({"uint64_t a = " + base + " + " + o + ";", op}, "ldp_simd");
        return true;
    }
    if (g == 0x3Cu || g == 0x3Du) { // single SIMD&FP register load/store
        uint32_t size = w >> 30, opc = (w >> 22) & 3u;
        if ((opc >> 1) && size != 0) { out = makeUnimpl(w, pc, "ldst_simd"); return true; }
        int n = (opc >> 1) ? 16 : (1 << size);
        uint32_t scale = (opc >> 1) ? 4u : size;
        bool Lb = (opc & 1u) != 0;
        std::string base = baseReg(rn);
        std::string acc = (Lb ? "rt_vld(c," : "rt_vst(c,") + std::to_string(rd) + ",a," + std::to_string(n) + ");";
        if (g == 0x3Du) {
            uint64_t off = static_cast<uint64_t>((w >> 10) & 0xFFFu) << scale;
            out = makeSeq({"uint64_t a = " + base + " + " + hexAddr(off) + ";", acc}, "ldst_simd");
            return true;
        }
        if (!((w >> 21) & 1u)) {
            int64_t simm = sx((w >> 12) & 0x1FFu, 9);
            uint32_t m = (w >> 10) & 3u;
            std::string o = hexU(static_cast<uint64_t>(simm), true);
            if (m == 1) { out = makeSeq({"uint64_t a = " + base + ";", acc, base + " = a + " + o + ";"}, "ldst_simd"); return true; }
            if (m == 3) { out = makeSeq({"uint64_t a = " + base + " + " + o + ";", base + " = a;", acc}, "ldst_simd"); return true; }
            out = makeSeq({"uint64_t a = " + base + " + " + o + ";", acc}, "ldst_simd");
            return true;
        }
        if (((w >> 10) & 3u) == 2) {
            uint32_t opt = (w >> 13) & 7u, s = (w >> 12) & 1u;
            if (opt != 2 && opt != 3 && opt != 6 && opt != 7) { out = makeUnimpl(w, pc, "ldst_simd"); return true; }
            std::string ext = extendExpr(rm, opt, s ? scale : 0u);
            out = makeSeq({"uint64_t a = " + base + " + " + ext + ";", acc}, "ldst_simd");
            return true;
        }
    }
    // LD1 / ST1 (1-4 registers, no interleave)
    if ((w & 0xBF200000u) == 0x0C000000u) {
        bool post = ((w >> 23) & 1u) != 0;
        if (!post && ((w >> 16) & 31u)) return false;
        int nregs = 0;
        switch ((w >> 12) & 15u) {
            case 7: nregs = 1; break;
            case 10: nregs = 2; break;
            case 6: nregs = 3; break;
            case 2: nregs = 4; break;
            default: out = makeUnimpl(w, pc, "ldn"); return true;
        }
        int nb = ((w >> 30) & 1u) ? 16 : 8;
        bool Lb = ((w >> 22) & 1u) != 0;
        std::string base = baseReg(rn);
        std::vector<std::string> stmts = {"uint64_t a = " + base + ";"};
        for (int i = 0; i < nregs; ++i) {
            stmts.push_back((Lb ? "rt_vld(c," : "rt_vst(c,") + std::to_string((rd + i) & 31) +
                            ",a+" + std::to_string(i * nb) + "," + std::to_string(nb) + ");");
        }
        if (post) {
            stmts.push_back(base + " = a + " + (rm == 31 ? std::to_string(nregs * nb) : regR(rm, true)) + ";");
        }
        out = makeSeqVec(stmts, "ld1_st1");
        return true;
    }
    return false;
}

bool tryLiftNeon(uint32_t w, uint64_t pc, int rd, int rn, int rm, LiftedInsn& out) {
    bool Q = ((w >> 30) & 1u) != 0;
    bool U = ((w >> 29) & 1u) != 0;
    uint32_t size = (w >> 22) & 3u;
    int nb = Q ? 16 : 8;
    const char* FT[2] = {"float", "double"};
    const char* UT[4] = {"uint8_t", "uint16_t", "uint32_t", "uint64_t"};
    const char* ST[4] = {"int8_t", "int16_t", "int32_t", "int64_t"};

    if ((w & 0x9F200400u) == 0x0E200400u) { // three same
        uint32_t op = (w >> 11) & 31u;
        if (op == 3) {
            if (!U) {
                const char* o[4] = {"VAND", "VBIC", "VORR", "VORN"};
                const char* mn[4] = {"vand", "vbic", "vorr", "vorn"};
                out = makeSeq({std::string("rt_vbin_i<uint64_t,") + o[size] + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, mn[size]);
                return true;
            }
            if (size == 0) {
                out = makeSeq({"rt_vbin_i<uint64_t,VEOR>(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, "veor");
                return true;
            }
            const char* mn[3] = {"bsl", "bit", "bif"};
            out = makeSeq({"rt_vbitsel(c," + std::to_string(size - 1) + "," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, mn[size - 1]);
            return true;
        }
        if (op >= 24) {
            uint32_t sz = size & 1u, s1 = size >> 1;
            if (sz && !Q) { out = makeUnimpl(w, pc, "v2d_in_64"); return true; }
            const char* F = FT[sz];
            const char* o = nullptr;
            if (!U && op == 26 && s1 == 0) o = "VFADD";
            else if (!U && op == 26 && s1 == 1) o = "VFSUB";
            else if (U && op == 27 && s1 == 0) o = "VFMUL";
            else if (U && op == 31 && s1 == 0) o = "VFDIV";
            else if (!U && op == 30 && s1 == 0) o = "VFMAX";
            else if (!U && op == 30 && s1 == 1) o = "VFMIN";
            else if (!U && op == 24 && s1 == 0) o = "VFMAXNM";
            else if (!U && op == 24 && s1 == 1) o = "VFMINNM";
            else if (!U && op == 28 && s1 == 0) o = "VFCMEQ";
            else if (U && op == 28 && s1 == 0) o = "VFCMGE";
            else if (U && op == 28 && s1 == 1) o = "VFCMGT";
            else if (U && op == 26 && s1 == 1) o = "VFABD";
            else if (!U && op == 25 && s1 == 0) o = "VFMLA";
            else if (!U && op == 25 && s1 == 1) o = "VFMLS";
            if (!o) { out = makeUnimpl(w, pc, "vfp3"); return true; }
            out = makeSeq({std::string("rt_vbin_f<") + F + "," + o + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, "vfp3");
            return true;
        }
        if (size == 3 && !Q) { out = makeUnimpl(w, pc, "v1d"); return true; }
        const char* T = UT[size];
        const char* o = nullptr;
        if (!U && op == 16) o = "VADD";
        else if (U && op == 16) o = "VSUB";
        else if (!U && op == 19) o = "VMUL";
        else if (U && op == 17) o = "VCMEQ";
        else if (!U && op == 17) o = "VCMTST";
        else if (!U && op == 6) o = "VCMGT";
        else if (U && op == 6) o = "VCMHI";
        else if (!U && op == 7) o = "VCMGE";
        else if (U && op == 7) o = "VCMHS";
        else if (!U && op == 12) o = "VSMAX";
        else if (!U && op == 13) o = "VSMIN";
        else if (U && op == 12) o = "VUMAX";
        else if (U && op == 13) o = "VUMIN";
        if (!o || (size == 3 && (std::strcmp(o, "VMUL") == 0 || std::strcmp(o, "VSMAX") == 0 || std::strcmp(o, "VSMIN") == 0 || std::strcmp(o, "VUMAX") == 0 || std::strcmp(o, "VUMIN") == 0))) {
            out = makeUnimpl(w, pc, "v3same");
            return true;
        }
        out = makeSeq({std::string("rt_vbin_i<") + T + "," + o + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, "v3same");
        return true;
    }

    if ((w & 0x9F3E0C00u) == 0x0E200800u) { // two-register misc
        uint32_t op = (w >> 12) & 31u;
        uint32_t sz = size & 1u, s1 = size >> 1;
        if (U && op == 5 && size == 0) {
            out = makeSeq({"rt_vun<uint8_t,VUNOT>(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(nb) + ");"}, "vnot");
            return true;
        }
        if (op == 11) {
            if (size == 3 && !Q) { out = makeUnimpl(w, pc, "v1d"); return true; }
            const char* o = U ? "VUNEG" : "VUABS";
            out = makeSeq({std::string("rt_vun<") + UT[size] + "," + o + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(nb) + ");"}, U ? "vneg" : "vabs");
            return true;
        }
        const char* fp = nullptr;
        if (!U && op == 15 && s1 == 1) fp = "VUFABS";
        else if (U && op == 15 && s1 == 1) fp = "VUFNEG";
        else if (U && op == 31 && s1 == 1) fp = "VUFSQRT";
        else if (!U && op == 29 && s1 == 0) fp = "VUSCVTF";
        else if (U && op == 29 && s1 == 0) fp = "VUUCVTF";
        else if (!U && op == 27 && s1 == 1) fp = "VUFCVTZS";
        else if (U && op == 27 && s1 == 1) fp = "VUFCVTZU";
        if (fp && (sz || Q)) {
            out = makeSeq({std::string("rt_vun<") + UT[2 + sz] + "," + fp + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(nb) + ");"}, "v2misc_fp");
            return true;
        }
        out = makeUnimpl(w, pc, "v2misc");
        return true;
    }

    if ((w & 0x9FE08400u) == 0x0E000400u) { // DUP / INS / UMOV / SMOV
        uint32_t imm5 = (w >> 16) & 31u, imm4 = (w >> 11) & 15u, op = (w >> 29) & 1u;
        int sz = -1;
        uint32_t idx = 0;
        if (imm5 & 1u) { sz = 0; idx = imm5 >> 1; }
        else if (imm5 & 2u) { sz = 1; idx = imm5 >> 2; }
        else if (imm5 & 4u) { sz = 2; idx = imm5 >> 3; }
        else if (imm5 & 8u) { sz = 3; idx = imm5 >> 4; }
        else { out = makeUnimpl(w, pc, "copy"); return true; }
        const char* T = UT[sz];
        if (op == 0 && imm4 == 0) {
            out = makeSeq({std::string("rt_vdup<") + T + ">(c," + std::to_string(rd) + ",rt_vget<" + T + ">(c," + std::to_string(rn) + "," + std::to_string(idx) + ")," + std::to_string(nb) + ");"}, "dup");
            return true;
        }
        if (op == 0 && imm4 == 1) {
            out = makeSeq({std::string("rt_vdup<") + T + ">(c," + std::to_string(rd) + ",(" + T + ")" + regR(rn, true) + "," + std::to_string(nb) + ");"}, "dup");
            return true;
        }
        if (op == 0 && imm4 == 3 && Q) {
            out = makeSeq({std::string("rt_vput<") + T + ">(c.vr[" + std::to_string(rd) + "]," + std::to_string(idx) + ",(" + T + ")" + regR(rn, true) + ");"}, "ins");
            return true;
        }
        if (op == 1 && Q) {
            out = makeSeq({std::string("rt_vput<") + T + ">(c.vr[" + std::to_string(rd) + "]," + std::to_string(idx) + ",rt_vget<" + T + ">(c," + std::to_string(rn) + "," + std::to_string(imm4 >> sz) + "));"}, "ins");
            return true;
        }
        if (op == 0 && imm4 == 7 && ((sz < 3 && !Q) || (sz == 3 && Q))) {
            out = makeSeq({regW(rd, Q, std::string("rt_vget<") + T + ">(c," + std::to_string(rn) + "," + std::to_string(idx) + ")")}, "umov");
            return true;
        }
        if (op == 0 && imm4 == 5 && sz < 3 && (sz < 2 || Q)) {
            out = makeSeq({regW(rd, Q, std::string("(uint64_t)(int64_t)rt_vget<") + ST[sz] + ">(c," + std::to_string(rn) + "," + std::to_string(idx) + ")")}, "smov");
            return true;
        }
        out = makeUnimpl(w, pc, "copy");
        return true;
    }

    if ((w & 0x9FF80400u) == 0x0F000400u) { // modified immediate (MOVI/MVNI/ORR/BIC)
        uint32_t cmode = (w >> 12) & 15u, op = (w >> 29) & 1u;
        uint32_t imm8 = (((w >> 16) & 7u) << 5) | ((w >> 5) & 31u);
        uint32_t hi = cmode >> 1;
        int mode = 0;
        if (hi < 6 && (cmode & 1u)) mode = op ? 2 : 1;
        uint64_t p = 0;
        if (hi < 4) {
            p = static_cast<uint64_t>(imm8) << (8 * hi);
            p |= (p << 32);
        } else if (hi < 6) {
            p = static_cast<uint64_t>(imm8) << (8 * (hi - 4));
            p |= (p << 16);
            p |= (p << 32);
        } else if (hi == 6) {
            p = (cmode == 12) ? ((static_cast<uint64_t>(imm8) << 8) | 0xFFull)
                              : ((static_cast<uint64_t>(imm8) << 16) | 0xFFFFull);
            p |= (p << 32);
        } else {
            if (cmode == 14 && !op) {
                p = static_cast<uint64_t>(imm8) * 0x0101010101010101ull;
            } else if (cmode == 14) {
                for (int i = 0; i < 8; ++i) {
                    if ((imm8 >> i) & 1u) p |= (0xFFull << (8 * i));
                }
            } else if (!op) {
                p = vfpExpandImm(imm8, false);
                p |= (p << 32);
            } else if (Q) {
                p = vfpExpandImm(imm8, true);
            } else {
                out = makeUnimpl(w, pc, "movi");
                return true;
            }
        }
        if (op && mode == 0 && hi < 7) p = ~p;
        const char* mn[3] = {"movi", "orr_imm", "bic_imm"};
        out = makeSeq({"rt_vimm(c," + std::to_string(rd) + "," + hexAddr(p) + "," + std::to_string(nb) + "," + std::to_string(mode) + ");"}, mn[mode]);
        return true;
    }

    if ((w & 0xBF208C00u) == 0x0E000800u) { // ZIP / UZP / TRN
        uint32_t opc = (w >> 12) & 7u;
        const char* k = nullptr;
        switch (opc) {
            case 1: k = "VUZP1"; break;
            case 2: k = "VTRN1"; break;
            case 3: k = "VZIP1"; break;
            case 5: k = "VUZP2"; break;
            case 6: k = "VTRN2"; break;
            case 7: k = "VZIP2"; break;
            default: break;
        }
        if (!k || (size == 3 && !Q)) { out = makeUnimpl(w, pc, "perm"); return true; }
        out = makeSeq({std::string("rt_vperm<") + UT[size] + "," + k + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + ");"}, "perm");
        return true;
    }

    if ((w & 0xBFE08400u) == 0x2E000000u) { // EXT
        uint32_t imm = (w >> 11) & 15u;
        if (!Q && imm >= 8) { out = makeUnimpl(w, pc, "ext"); return true; }
        out = makeSeq({"rt_vext(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + "," + std::to_string(imm) + ");"}, "ext");
        return true;
    }

    if ((w & 0x9F800400u) == 0x0F000400u) { // shift by immediate
        uint32_t immh = (w >> 19) & 15u, immb = (w >> 16) & 7u, op = (w >> 11) & 31u;
        if (immh == 0) return false;
        int sz = (immh & 8u) ? 3 : (immh & 4u) ? 2 : (immh & 2u) ? 1 : 0;
        int esize = 8 << sz;
        int v = static_cast<int>((immh << 3) | immb);
        if (op == 0) {
            if (sz == 3 && !Q) { out = makeUnimpl(w, pc, "v1d"); return true; }
            int k = U ? 1 : 2;
            out = makeSeq({std::string("rt_vshift<") + UT[sz] + "," + std::to_string(k) + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(2 * esize - v) + "," + std::to_string(nb) + ");"}, U ? "ushr" : "sshr");
            return true;
        }
        if (op == 10 && !U) {
            if (sz == 3 && !Q) { out = makeUnimpl(w, pc, "v1d"); return true; }
            out = makeSeq({std::string("rt_vshift<") + UT[sz] + ",0>(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(v - esize) + "," + std::to_string(nb) + ");"}, "shl");
            return true;
        }
        if (op == 20 && sz < 3) {
            out = makeSeq({std::string("rt_vshll<") + UT[sz] + "," + UT[sz + 1] + "," + (U ? "false" : "true") + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(v - esize) + "," + (Q ? "true" : "false") + ");"}, U ? "ushll" : "sshll");
            return true;
        }
        out = makeUnimpl(w, pc, "vshift");
        return true;
    }

    if ((w & 0x9F000400u) == 0x0F000000u) { // vector x element (FP)
        uint32_t op = (w >> 12) & 15u, H = (w >> 11) & 1u, L = (w >> 21) & 1u;
        if ((size & 2u) && (!U && (op == 1 || op == 5 || op == 9))) {
            uint32_t sz = size & 1u;
            if (sz && (L || !Q)) { out = makeUnimpl(w, pc, "velem"); return true; }
            uint32_t idx = sz ? H : ((H << 1) | L);
            const char* F = FT[sz];
            const char* o = (op == 1) ? "VFMLA" : (op == 5) ? "VFMLS" : "VFMUL";
            out = makeSeq({std::string("rt_vbin_f<") + F + "," + o + ">(c," + std::to_string(rd) + "," + std::to_string(rn) + "," + std::to_string(rm) + "," + std::to_string(nb) + "," + std::to_string(idx) + ");"}, "velem");
            return true;
        }
        out = makeUnimpl(w, pc, "velem");
        return true;
    }
    return false;
}

bool tryLiftFpOrSimd(uint32_t w, uint64_t pc, int rd, int rn, int rm, LiftedInsn& out) {
    uint32_t top = (w >> 24) & 0x7Fu;
    if (top == 0x1Eu || top == 0x1Fu) {
        return tryLiftScalarFp(w, pc, rd, rn, rm, out);
    }
    if (tryLiftFpLdSt(w, pc, rd, rn, rm, out)) {
        return true;
    }
    if (((w >> 28) & 1u) == 0 && (((w >> 24) & 0x1Fu) == 0x0Eu || ((w >> 24) & 0x1Fu) == 0x0Fu)) {
        return tryLiftNeon(w, pc, rd, rn, rm, out);
    }
    return false;
}

} // namespace

// ------------------------------------------------------------------------------------------------
// Full AArch64 -> C++ Instruction Lifter
// ------------------------------------------------------------------------------------------------
LiftedInsn liftA64Instruction(uint32_t w, uint64_t pc) {
    bool sf = (w >> 31) != 0;
    int rd = static_cast<int>(w & 31u);
    int rn = static_cast<int>((w >> 5) & 31u);
    int rm = static_cast<int>((w >> 16) & 31u);

    LiftedInsn fpOut;
    if (tryLiftFpOrSimd(w, pc, rd, rn, rm, fpOut)) {
        return fpOut;
    }

    // ---- system / hints / barriers ----
    if ((w & 0xFFFFF01Fu) == 0xD503201Fu) return makeSeq({}, "hint");
    if ((w & 0xFFFFF0FFu) == 0xD50330BFu || (w & 0xFFFFF0FFu) == 0xD503309Fu || (w & 0xFFFFF0FFu) == 0xD50330DFu) {
        return makeSeq({"__atomic_thread_fence(__ATOMIC_SEQ_CST);"}, "barrier");
    }
    if (w == 0xD503305Fu) return makeSeq({"c.ex_addr = ~0ull;"}, "clrex");
    if ((w & 0xFFE0001Fu) == 0xD4000001u) {
        return makeSeq({"rt_svc(c, " + std::to_string((w >> 5) & 0xFFFFu) + ");"}, "svc");
    }
    if ((w & 0xFFE0001Fu) == 0xD4200000u) return makeUnimpl(w, pc, "brk");
    if ((w & 0xFFFFFFE0u) == 0xD53BD040u) return makeSeq({regW(rd, true, "c.tpidr_el0")}, "mrs");
    if ((w & 0xFFFFFFE0u) == 0xD53BD060u) return makeSeq({regW(rd, true, "c.tpidrro_el0")}, "mrs");
    if ((w & 0xFFFFFFE0u) == 0xD53BE040u) return makeSeq({regW(rd, true, "rt_cntvct()")}, "mrs");
    if ((w & 0xFFFFFFE0u) == 0xD53BE000u) return makeSeq({regW(rd, true, "rt_cntfrq()")}, "mrs");
    if ((w & 0xFFFFFFE0u) == 0xD53B00E0u) return makeSeq({regW(rd, true, "4ull")}, "mrs");
    if ((w & 0xFFFFFFE0u) == 0xD50B7420u) {
        return makeSeq({"memset(g_mem + (" + regR(rd, true) + " & ~63ull), 0, 64);"}, "dczva");
    }

    // ---- branches ----
    if (((w >> 26) & 0x1Fu) == 5u) {
        LiftedInsn out;
        out.kind = sf ? LiftedInsn::Kind::Bl : LiftedInsn::Kind::B;
        out.target = pc + static_cast<uint64_t>(sx(w & 0x3FFFFFFu, 26) * 4);
        out.mn = sf ? "bl" : "b";
        return out;
    }
    if ((w >> 24) == 0x54u && ((w >> 4) & 1u) == 0) {
        LiftedInsn out;
        out.kind = LiftedInsn::Kind::Cb;
        out.cond = "rt_cond(c, " + std::to_string(w & 15u) + ")";
        out.target = pc + static_cast<uint64_t>(sx((w >> 5) & 0x7FFFFu, 19) * 4);
        out.mn = "b.cond";
        return out;
    }
    if (((w >> 25) & 0x3Fu) == 0x1Au) {
        LiftedInsn out;
        out.kind = LiftedInsn::Kind::Cb;
        std::string z = regR(rd, sf);
        out.cond = "(" + z + ") " + (((w >> 24) & 1u) ? "!= 0" : "== 0");
        out.target = pc + static_cast<uint64_t>(sx((w >> 5) & 0x7FFFFu, 19) * 4);
        out.mn = "cbz";
        return out;
    }
    if (((w >> 25) & 0x3Fu) == 0x1Bu) {
        LiftedInsn out;
        out.kind = LiftedInsn::Kind::Cb;
        uint32_t bit = ((sf ? 1u : 0u) << 5) | ((w >> 19) & 0x1Fu);
        std::string z = regR(rd, true);
        out.cond = "(((" + z + ") >> " + std::to_string(bit) + ") & 1) " + (((w >> 24) & 1u) ? "!= 0" : "== 0");
        out.target = pc + static_cast<uint64_t>(sx((w >> 5) & 0x3FFFu, 14) * 4);
        out.mn = "tbz";
        return out;
    }
    if ((w & 0xFFFFFC1Fu) == 0xD61F0000u) {
        LiftedInsn out;
        out.kind = LiftedInsn::Kind::Br;
        out.reg = rn;
        out.mn = "br";
        return out;
    }
    if ((w & 0xFFFFFC1Fu) == 0xD63F0000u) {
        return makeSeq({"uint64_t t = " + regR(rn, true) + ";",
                        "c.x[30] = " + hexAddr(pc + 4) + ";",
                        "rt_call(c, t);"}, "blr");
    }
    if ((w & 0xFFFFFC1Fu) == 0xD65F0000u) {
        LiftedInsn out;
        out.kind = LiftedInsn::Kind::Ret;
        out.mn = "ret";
        return out;
    }

    // ---- data processing (immediate) ----
    if (((w >> 23) & 0x3Fu) == 0x22u) { // add/sub imm
        uint64_t imm = static_cast<uint64_t>((w >> 10) & 0xFFFu) << (((w >> 22) & 1u) ? 12 : 0);
        bool S = ((w >> 29) & 1u) != 0;
        bool sub = ((w >> 30) & 1u) != 0;
        return makeSeq({emitAdds(sf, regR(rn, sf, true), hexU(imm, sf), sub, S, rd, !S)}, "addsub");
    }
    if (((w >> 23) & 0x3Fu) == 0x24u) { // logical imm
        uint64_t m = 0;
        if (!decodeBitmaskImm((w >> 22) & 1u, (w >> 10) & 0x3Fu, (w >> 16) & 0x3Fu, sf ? 64 : 32, m)) {
            return makeUnimpl(w, pc, "badimm");
        }
        uint32_t opc = (w >> 29) & 3u;
        const char* ops[4] = {"&", "|", "^", "&"};
        std::string e = regR(rn, sf) + " " + ops[opc] + " " + hexU(m, sf);
        if (opc == 3) {
            return makeSeq({std::string(sf ? "uint64_t" : "uint32_t") + " r = " + e + ";",
                            std::string(sf ? "rt_logic_flags64(c, r);" : "rt_logic_flags32(c, r);"),
                            regW(rd, sf, "r")}, "ands");
        }
        return makeSeq({regW(rd, sf, e, true)}, "logic");
    }
    if (((w >> 23) & 0x3Fu) == 0x25u) { // move wide
        uint32_t opc = (w >> 29) & 3u, hw = (w >> 21) & 3u;
        uint64_t imm = (w >> 5) & 0xFFFFu;
        uint32_t s = hw * 16u;
        if (opc == 0) return makeSeq({regW(rd, sf, hexU(~(imm << s), sf))}, "movn");
        if (opc == 2) return makeSeq({regW(rd, sf, hexU(imm << s, sf))}, "movz");
        if (opc == 3) {
            return makeSeq({regW(rd, sf, "(" + regR(rd, sf) + " & " + hexU(~(0xFFFFull << s), sf) + ") | " + hexU(imm << s, sf))}, "movk");
        }
        return makeUnimpl(w, pc);
    }
    if (((w >> 24) & 0x1Fu) == 0x10u) { // adr / adrp
        int64_t imm = sx((((w >> 5) & 0x7FFFFu) << 2) | ((w >> 29) & 3u), 21);
        uint64_t v = sf ? ((pc & ~0xFFFfull) + static_cast<uint64_t>(imm << 12))
                        : (pc + static_cast<uint64_t>(imm));
        return makeSeq({regW(rd, true, hexU(v, true))}, "adr");
    }
    if (((w >> 23) & 0x3Fu) == 0x26u) { // bitfield (SBFM / BFM / UBFM)
        uint32_t opc = (w >> 29) & 3u, immr = (w >> 16) & 0x3Fu, imms = (w >> 10) & 0x3Fu;
        uint32_t ds = sf ? 64u : 32u;
        if (opc == 3 || (!sf && (immr >= 32 || imms >= 32))) return makeUnimpl(w, pc);
        std::string src = regR(rn, sf);
        if (opc == 1) { // BFM
            uint32_t wd = 0, put = 0;
            std::string fld;
            if (imms >= immr) {
                wd = imms - immr + 1;
                put = 0;
                fld = "((" + src + " >> " + std::to_string(immr) + ") & " + hexU(bitMask(static_cast<int>(wd)), sf) + ")";
            } else {
                wd = imms + 1;
                put = ds - immr;
                fld = "(" + src + " & " + hexU(bitMask(static_cast<int>(wd)), sf) + ")";
            }
            uint64_t m = bitMask(static_cast<int>(wd)) << put;
            return makeSeq({regW(rd, sf, "(" + regR(rd, sf) + " & " + hexU(~m, sf) + ") | (" + fld + " << " + std::to_string(put) + ")")}, "bfm");
        }
        if (imms >= immr) {
            uint32_t wd = imms - immr + 1;
            std::string f = "(((uint64_t)" + src + " >> " + std::to_string(immr) + ") & " + hexU(bitMask(static_cast<int>(wd)), true) + ")";
            std::string e = (opc == 0)
                ? ("(uint64_t)(((int64_t)(" + f + " << " + std::to_string(64 - wd) + ")) >> " + std::to_string(64 - wd) + ")")
                : f;
            return makeSeq({regW(rd, sf, e)}, opc == 0 ? "sbfm" : "ubfm");
        } else {
            uint32_t wd = imms + 1;
            std::string f = "((uint64_t)" + src + " & " + hexU(bitMask(static_cast<int>(wd)), true) + ")";
            if (opc == 0) {
                f = "(uint64_t)(((int64_t)(" + f + " << " + std::to_string(64 - wd) + ")) >> " + std::to_string(64 - wd) + ")";
            }
            return makeSeq({regW(rd, sf, "(" + f + " << " + std::to_string(ds - immr) + ")")}, opc == 0 ? "sbfm" : "ubfm");
        }
    }
    if (((w >> 23) & 0x3Fu) == 0x27u && !((w >> 21) & 1u)) { // extr
        uint32_t imms = (w >> 10) & 0x3Fu;
        std::string a = regR(rn, sf), b = regR(rm, sf);
        if (imms == 0) return makeSeq({regW(rd, sf, b)}, "extr");
        uint32_t ds = sf ? 64u : 32u;
        return makeSeq({regW(rd, sf, "(" + b + " >> " + std::to_string(imms) + ") | (" + a + " << " + std::to_string(ds - imms) + ")")}, "extr");
    }

    // ---- data processing (register) ----
    if (((w >> 24) & 0x1Fu) == 0x0Bu) { // add/sub shifted or extended
        bool S = ((w >> 29) & 1u) != 0, sub = ((w >> 30) & 1u) != 0;
        if ((w >> 21) & 1u) {
            uint32_t opt = (w >> 13) & 7u, sh = (w >> 10) & 7u;
            std::string b = extendExpr(rm, opt, sh);
            if (!sf) b = "(uint32_t)(" + b + ")";
            return makeSeq({emitAdds(sf, regR(rn, sf, true), b, sub, S, rd, !S)}, "addsub_ext");
        }
        uint32_t typ = (w >> 22) & 3u, amt = (w >> 10) & 0x3Fu;
        if (typ == 3 || (!sf && amt >= 32)) return makeUnimpl(w, pc);
        return makeSeq({emitAdds(sf, regR(rn, sf), shiftedExpr(regR(rm, sf), sf, typ, amt), sub, S, rd)}, "addsub_reg");
    }
    if (((w >> 24) & 0x1Fu) == 0x0Au) { // logical shifted
        uint32_t opc = (w >> 29) & 3u, typ = (w >> 22) & 3u, N = (w >> 21) & 1u, amt = (w >> 10) & 0x3Fu;
        if (!sf && amt >= 32) return makeUnimpl(w, pc);
        std::string b = shiftedExpr(regR(rm, sf), sf, typ, amt);
        if (N) b = "~(" + b + ")";
        std::string a = regR(rn, sf);
        if (opc == 1 && rn == 31 && !N && typ == 0 && amt == 0) {
            return makeSeq({regW(rd, sf, regR(rm, sf))}, "mov");
        }
        const char* ops[4] = {"&", "|", "^", "&"};
        if (opc == 3) {
            return makeSeq({std::string(sf ? "uint64_t" : "uint32_t") + " r = " + a + " & " + b + ";",
                            std::string(sf ? "rt_logic_flags64(c, r);" : "rt_logic_flags32(c, r);"),
                            regW(rd, sf, "r")}, "ands");
        }
        return makeSeq({regW(rd, sf, a + " " + ops[opc] + " " + b)}, "logic_reg");
    }
    if ((w & 0x1FE0FC00u) == 0x1A000000u) { // adc / sbc
        bool S = ((w >> 29) & 1u) != 0, sub = ((w >> 30) & 1u) != 0;
        std::string a = regR(rn, sf), b = regR(rm, sf);
        if (S) {
            std::string f = sf ? "rt_adds64" : "rt_adds32";
            return makeSeq({regW(rd, sf, f + "(c, " + a + ", " + (sub ? "~(" + b + ")" : b) + ", c.c)")}, "adcs");
        }
        return makeSeq({regW(rd, sf, a + " + " + (sub ? "~(" + b + ")" : b) + " + (uint64_t)c.c")}, "adc");
    }
    if ((w & 0x3FE00410u) == 0x3A400000u) { // ccmp / ccmn
        bool sub = ((w >> 30) & 1u) != 0, imm = ((w >> 11) & 1u) != 0;
        uint32_t cond = (w >> 12) & 15u, nzcv = w & 15u;
        std::string b = imm ? hexU(static_cast<uint64_t>(rm), sf) : regR(rm, sf);
        std::string f = sf ? "rt_adds64" : "rt_adds32";
        std::string fl = "c.n = " + std::to_string((nzcv >> 3) & 1u) +
                         "; c.z = " + std::to_string((nzcv >> 2) & 1u) +
                         "; c.c = " + std::to_string((nzcv >> 1) & 1u) +
                         "; c.v = " + std::to_string(nzcv & 1u) + ";";
        return makeSeq({"if (rt_cond(c, " + std::to_string(cond) + ")) { (void)" + f + "(c, " + regR(rn, sf) + ", " + (sub ? "~(" + b + ")" : b) + ", " + (sub ? "1" : "0") + "); } else { " + fl + " }"}, "ccmp");
    }
    if ((w & 0x3FE00000u) == 0x1A800000u && !((w >> 11) & 1u)) { // csel family
        uint32_t op = (w >> 30) & 1u, o2 = (w >> 10) & 1u, cond = (w >> 12) & 15u;
        std::string b = regR(rm, sf);
        std::string alt = (op * 2 + o2 == 0) ? b
                        : (op * 2 + o2 == 1) ? (b + " + 1")
                        : (op * 2 + o2 == 2) ? ("~(" + b + ")")
                                             : ("(0 - " + b + ")");
        return makeSeq({regW(rd, sf, "rt_cond(c, " + std::to_string(cond) + ") ? " + regR(rn, sf) + " : (" + alt + ")")}, "csel");
    }
    if ((w & 0x7FE00000u) == 0x1AC00000u) { // 2-source (udiv, sdiv, lslv, lsrv, asrv, rorv)
        uint32_t opc = (w >> 10) & 0x3Fu;
        std::string a = regR(rn, sf), b = regR(rm, sf);
        int n = sf ? 64 : 32;
        std::string e;
        switch (opc) {
            case 2: e = "rt_udiv" + std::to_string(n) + "(" + a + ", " + b + ")"; break;
            case 3: e = "rt_sdiv" + std::to_string(n) + "(" + a + ", " + b + ")"; break;
            case 8: e = a + " << (" + b + " & " + std::to_string(n - 1) + ")"; break;
            case 9: e = a + " >> (" + b + " & " + std::to_string(n - 1) + ")"; break;
            case 10:
                e = sf ? ("(uint64_t)((int64_t)" + a + " >> (" + b + " & 63))")
                       : ("(uint32_t)((int32_t)" + a + " >> (" + b + " & 31))");
                break;
            case 11: e = "rt_ror" + std::to_string(n) + "(" + a + ", (" + b + " & " + std::to_string(n - 1) + "))"; break;
            default: return makeUnimpl(w, pc);
        }
        return makeSeq({regW(rd, sf, e)}, "dp2");
    }
    if ((w & 0x7FE00000u) == 0x5AC00000u) { // 1-source integer (rbit, rev16, rev32, rev64, clz, cls)
        uint32_t opc = (w >> 10) & 0x3Fu;
        std::string a = regR(rn, sf);
        if (opc == 2 && !sf) return makeSeq({regW(rd, false, "__builtin_bswap32(" + a + ")")}, "rev32");
        if (opc == 3 && sf)  return makeSeq({regW(rd, true, "__builtin_bswap64(" + a + ")")}, "rev64");
        if (opc == 2 && sf)  return makeSeq({regW(rd, true, "(((uint64_t)__builtin_bswap32((uint32_t)" + a + ")) | ((uint64_t)__builtin_bswap32((uint32_t)(" + a + " >> 32)) << 32))")}, "rev32");
        if (opc == 4) {
            std::string clzExpr = sf ? ("(" + a + " ? (uint64_t)__builtin_clzll(" + a + ") : 64ull)")
                                     : ("(" + a + " ? (uint32_t)__builtin_clz(" + a + ") : 32u)");
            return makeSeq({regW(rd, sf, clzExpr)}, "clz");
        }
        return makeUnimpl(w, pc, "dp1");
    }
    if (((w >> 24) & 0x1Fu) == 0x1Bu) { // 3-source (madd, msub, smaddl, umaddl, smulh, umulh)
        uint32_t op31 = (w >> 21) & 7u, o0 = (w >> 15) & 1u;
        int ra = static_cast<int>((w >> 10) & 0x1Fu);
        std::string a = regR(rn, sf), b = regR(rm, sf), acc = regR(ra, sf);
        const char* sgn = o0 ? " - " : " + ";
        if (op31 == 0) return makeSeq({regW(rd, sf, acc + sgn + a + " * " + b)}, "madd");
        if (op31 == 1) {
            return makeSeq({regW(rd, true, regR(ra, true) + sgn + "(uint64_t)((int64_t)(int32_t)" + regR(rn, false) + " * (int64_t)(int32_t)" + regR(rm, false) + ")")}, "smaddl");
        }
        if (op31 == 5) {
            return makeSeq({regW(rd, true, regR(ra, true) + sgn + "(uint64_t)((uint64_t)(uint32_t)" + regR(rn, false) + " * (uint64_t)(uint32_t)" + regR(rm, false) + ")")}, "umaddl");
        }
        if (op31 == 2 && !o0) {
            return makeSeq({regW(rd, true, "(uint64_t)(((__int128)(int64_t)" + regR(rn, true) + " * (int64_t)" + regR(rm, true) + ") >> 64)")}, "smulh");
        }
        if (op31 == 6 && !o0) {
            return makeSeq({regW(rd, true, "(uint64_t)(((unsigned __int128)" + regR(rn, true) + " * " + regR(rm, true) + ") >> 64)")}, "umulh");
        }
        return makeUnimpl(w, pc);
    }

    // ---- loads / stores (integer + atomics) ----
    uint32_t g = (w >> 24) & 0x3Fu;
    if (g == 0x08u) { // exclusive / acquire-release + LSE CAS
        uint32_t size = w >> 30, Lb = (w >> 22) & 1u, o2 = (w >> 23) & 1u, o1 = (w >> 21) & 1u;
        const char* T = (size == 0) ? "uint8_t" : (size == 1) ? "uint16_t" : (size == 2) ? "uint32_t" : "uint64_t";
        std::string base = baseReg(rn);
        int rs = static_cast<int>((w >> 16) & 31u);
        if (o1 && !o2 && ((w >> 10) & 0x3Fu) == 0x1Fu) { // CAS / CASA / CASL / CASAL
            return makeSeq({
                std::string("uint64_t a = ") + base + "; " + T + " exp = (" + T + ")" + regR(rs, size == 3) + ";",
                std::string("__atomic_compare_exchange_n((") + T + "*)(g_mem + a), &exp, (" + T + ")" + regR(rd, size == 3) + ", false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);",
                regW(rs, size == 3, "(uint64_t)exp")
            }, "cas");
        }
        if (o1) return makeUnimpl(w, pc, "casp/cas");
        if (Lb) {
            if (o2) {
                return makeSeq({"uint64_t a = " + base + ";",
                                regW(rd, true, std::string("__atomic_load_n((") + T + "*)(g_mem + a), __ATOMIC_SEQ_CST)")}, "ldar");
            }
            return makeSeq({"uint64_t a = " + base + ";",
                            std::string("c.ex_addr = a; c.ex_val = rt_ld<") + T + ">(a);",
                            regW(rd, true, "c.ex_val")}, "ldxr");
        }
        if (o2) {
            return makeSeq({"uint64_t a = " + base + ";",
                            std::string("__atomic_store_n((") + T + "*)(g_mem + a), (" + T + ")" + regR(rd, true) + ", __ATOMIC_SEQ_CST);"}, "stlr");
        }
        return makeSeq({
            std::string("uint64_t a = ") + base + "; " + T + " exp = (" + T + ")c.ex_val;",
            std::string("bool ok = c.ex_addr == a && __atomic_compare_exchange_n((") + T + "*)(g_mem + a), &exp, (" + T + ")" + regR(rd, true) + ", false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);",
            regW(rs, false, "ok ? 0u : 1u"),
            "c.ex_addr = ~0ull;"
        }, "stxr");
    }
    if (g == 0x18u) { // ldr literal
        if ((w >> 26) & 1u) return makeUnimpl(w, pc, "ldr_lit_simd");
        uint32_t opc = w >> 30;
        uint64_t a = pc + static_cast<uint64_t>(sx((w >> 5) & 0x7FFFFu, 19) * 4);
        std::string addrStr = hexAddr(a);
        if (opc == 0) return makeSeq({regW(rd, true, "rt_ld<uint32_t>(" + addrStr + ")")}, "ldr_lit");
        if (opc == 1) return makeSeq({regW(rd, true, "rt_ld<uint64_t>(" + addrStr + ")")}, "ldr_lit");
        if (opc == 2) return makeSeq({regW(rd, true, "(uint64_t)(int64_t)rt_ld<int32_t>(" + addrStr + ")")}, "ldr_lit");
        return makeSeq({}, "prfm");
    }
    if (((w >> 27) & 7u) == 5u && !((w >> 26) & 1u)) { // load/store pair (integer)
        uint32_t opc = w >> 30, Lb = (w >> 22) & 1u, ptype = (w >> 23) & 7u;
        if (opc == 3) return makeUnimpl(w, pc);
        int scale = (opc < 2) ? 2 : 3;
        int64_t off = sx((w >> 15) & 0x7Fu, 7) << scale;
        int rt2 = static_cast<int>((w >> 10) & 31u);
        std::string base = baseReg(rn);
        const char* T = (opc == 0) ? "uint32_t" : "uint64_t";
        int sz = 1 << scale;
        std::vector<std::string> acc;
        if (Lb) {
            if (opc == 1) {
                acc.push_back(regW(rd, true, "(uint64_t)(int64_t)rt_ld<int32_t>(a)"));
                acc.push_back(regW(rt2, true, "(uint64_t)(int64_t)rt_ld<int32_t>(a + 4)"));
            } else {
                acc.push_back(regW(rd, true, std::string("rt_ld<") + T + ">(a)"));
                acc.push_back(regW(rt2, true, std::string("rt_ld<") + T + ">(a + " + std::to_string(sz) + ")"));
            }
        } else {
            acc.push_back(std::string("rt_st<") + T + ">(a, (" + T + ")" + regR(rd, true) + ");");
            acc.push_back(std::string("rt_st<") + T + ">(a + " + std::to_string(sz) + ", (" + T + ")" + regR(rt2, true) + ");");
        }
        std::string o = hexU(static_cast<uint64_t>(off), true);
        if (ptype == 1) {
            std::vector<std::string> stmts = {"uint64_t a = " + base + ";"};
            stmts.insert(stmts.end(), acc.begin(), acc.end());
            stmts.push_back(base + " = a + " + o + ";");
            return makeSeqVec(stmts, "ldp_post");
        }
        if (ptype == 3) {
            std::vector<std::string> stmts = {"uint64_t a = " + base + " + " + o + ";", base + " = a;"};
            stmts.insert(stmts.end(), acc.begin(), acc.end());
            return makeSeqVec(stmts, "ldp_pre");
        }
        std::vector<std::string> stmts = {"uint64_t a = " + base + " + " + o + ";"};
        stmts.insert(stmts.end(), acc.begin(), acc.end());
        return makeSeqVec(stmts, "ldp");
    }
    if ((g == 0x38u || g == 0x39u) && !((w >> 26) & 1u)) { // single register load/store + LSE atomics
        uint32_t size = w >> 30, opc = (w >> 22) & 3u;
        const char* T = (size == 0) ? "uint8_t" : (size == 1) ? "uint16_t" : (size == 2) ? "uint32_t" : "uint64_t";
        const char* S = (size == 0) ? "int8_t" : (size == 1) ? "int16_t" : (size == 2) ? "int32_t" : "int64_t";
        std::string base = baseReg(rn);

        // LSE Atomic memory operations (LDADD / LDCLR / LDEOR / LDSET / SWP)
        if (g == 0x38u && ((w >> 21) & 1u) && ((w >> 10) & 3u) == 0 && ((w >> 15) & 1u) == 0) {
            uint32_t op3 = (w >> 12) & 7u;
            std::string val = regR(rm, size == 3);
            std::string addr = "uint64_t a = " + base + ";";
            if (op3 == 0) { // LDADD
                return makeSeq({addr, regW(rd, size == 3, std::string("(uint64_t)__atomic_fetch_add((") + T + "*)(g_mem + a), (" + T + ")" + val + ", __ATOMIC_SEQ_CST)")}, "ldadd");
            }
            if (op3 == 1) { // LDCLR
                return makeSeq({addr, regW(rd, size == 3, std::string("(uint64_t)__atomic_fetch_and((") + T + "*)(g_mem + a), (" + T + ")~(" + val + "), __ATOMIC_SEQ_CST)")}, "ldclr");
            }
            if (op3 == 2) { // LDEOR
                return makeSeq({addr, regW(rd, size == 3, std::string("(uint64_t)__atomic_fetch_xor((") + T + "*)(g_mem + a), (" + T + ")" + val + ", __ATOMIC_SEQ_CST)")}, "ldeor");
            }
            if (op3 == 3) { // LDSET
                return makeSeq({addr, regW(rd, size == 3, std::string("(uint64_t)__atomic_fetch_or((") + T + "*)(g_mem + a), (" + T + ")" + val + ", __ATOMIC_SEQ_CST)")}, "ldset");
            }
            if (op3 == 4 && opc == 3) { // SWP
                return makeSeq({addr, regW(rd, size == 3, std::string("(uint64_t)__atomic_exchange_n((") + T + "*)(g_mem + a), (" + T + ")" + val + ", __ATOMIC_SEQ_CST)")}, "swp");
            }
        }

        std::string acc;
        if (opc == 0) {
            acc = std::string("rt_st<") + T + ">(a, (" + T + ")" + regR(rd, true) + ");";
        } else if (opc == 1) {
            acc = regW(rd, true, std::string("rt_ld<") + T + ">(a)");
        } else if (opc == 2 && size < 3) {
            acc = regW(rd, true, std::string("(uint64_t)(int64_t)rt_ld<") + S + ">(a)");
        } else if (opc == 3 && size < 2) {
            acc = regW(rd, false, std::string("(uint32_t)(int32_t)rt_ld<") + S + ">(a)");
        } else if (opc == 2 && size == 3) {
            return makeSeq({}, "prfm");
        } else {
            return makeUnimpl(w, pc);
        }

        if (g == 0x39u) {
            uint64_t off = static_cast<uint64_t>((w >> 10) & 0xFFFu) << size;
            return makeSeq({"uint64_t a = " + base + " + " + hexAddr(off) + ";", acc}, "ldst");
        }
        if (!((w >> 21) & 1u)) {
            int64_t simm = sx((w >> 12) & 0x1FFu, 9);
            uint32_t m = (w >> 10) & 3u;
            std::string o = hexU(static_cast<uint64_t>(simm), true);
            if (m == 1) return makeSeq({"uint64_t a = " + base + ";", acc, base + " = a + " + o + ";"}, "ldst_post");
            if (m == 3) return makeSeq({"uint64_t a = " + base + " + " + o + ";", base + " = a;", acc}, "ldst_pre");
            return makeSeq({"uint64_t a = " + base + " + " + o + ";", acc}, "ldur");
        }
        if (((w >> 10) & 3u) == 2) {
            uint32_t opt = (w >> 13) & 7u, s = (w >> 12) & 1u;
            if (opt != 2 && opt != 3 && opt != 6 && opt != 7) return makeUnimpl(w, pc);
            std::string ext = extendExpr(rm, opt, s ? size : 0u);
            return makeSeq({"uint64_t a = " + base + " + " + ext + ";", acc}, "ldst_reg");
        }
    }

    return makeUnimpl(w, pc);
}

// ------------------------------------------------------------------------------------------------
// NSO0 Unpacking, MOD0 ELF Relocation & Function Boundary Discovery (mirrors nso.py + recomp.py)
// ------------------------------------------------------------------------------------------------
namespace {

struct NsoImage {
    std::string buildIdHex;
    uint64_t base = 0x08000000ull;
    std::vector<uint8_t> image;
    uint32_t textOff = 0, textSize = 0;
    uint32_t roOff = 0, roSize = 0;
    uint32_t dataOff = 0, dataSize = 0;
    uint32_t ehHdrStart = 0, ehHdrEnd = 0;
    bool hasEhHdr = false;
    std::map<uint64_t, std::string> imports;
    std::vector<uint32_t> relocPtrOffsets;
};

uint32_t readLe32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
int32_t readLeI32(const uint8_t* p) { return static_cast<int32_t>(readLe32(p)); }
uint64_t readLe64(const uint8_t* p) {
    return uint64_t(readLe32(p)) | (uint64_t(readLe32(p + 4)) << 32);
}
int64_t readLeI64(const uint8_t* p) { return static_cast<int64_t>(readLe64(p)); }
void writeLe64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
}

std::vector<uint8_t> decompressLz4Block(const uint8_t* src, size_t srcLen, size_t outSize) {
    std::vector<uint8_t> out;
    out.reserve(outSize);
    size_t i = 0;
    while (i < srcLen) {
        uint8_t tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            while (true) {
                if (i >= srcLen) throw std::runtime_error("corrupt LZ4 literal length");
                uint8_t b = src[i++];
                lit += b;
                if (b != 255) break;
            }
        }
        if (i + lit > srcLen) throw std::runtime_error("corrupt LZ4 literal slice");
        out.insert(out.end(), src + i, src + i + lit);
        i += lit;
        if (i >= srcLen) break;
        if (i + 2 > srcLen) throw std::runtime_error("corrupt LZ4 offset");
        size_t off = size_t(src[i]) | (size_t(src[i + 1]) << 8);
        i += 2;
        size_t ml = (tok & 15u);
        if (ml == 15) {
            while (true) {
                if (i >= srcLen) throw std::runtime_error("corrupt LZ4 match length");
                uint8_t b = src[i++];
                ml += b;
                if (b != 255) break;
            }
        }
        ml += 4;
        if (off == 0 || off > out.size()) throw std::runtime_error("invalid LZ4 back-reference");
        size_t s = out.size() - off;
        for (size_t k = 0; k < ml; ++k) {
            out.push_back(out[s + (k % off)]);
        }
        if (out.size() > outSize) throw std::runtime_error("LZ4 output overflow");
    }
    if (out.size() != outSize) {
        throw std::runtime_error("LZ4 output size mismatch");
    }
    return out;
}

NsoImage loadAndRelocateNso(const std::string& path, uint64_t base) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open NSO file: " + path);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
    if (data.size() < 0x70 || std::memcmp(data.data(), "NSO0", 4) != 0) {
        throw std::runtime_error("Not a valid NSO0 binary: " + path);
    }

    NsoImage nso;
    nso.base = base;
    uint32_t flags = readLe32(&data[0x0C]);
    uint32_t segFileOff[3], segMemOff[3], segSize[3], compSize[3];
    for (int i = 0; i < 3; ++i) {
        segFileOff[i] = readLe32(&data[0x10 + 0x10 * i]);
        segMemOff[i]  = readLe32(&data[0x14 + 0x10 * i]);
        segSize[i]    = readLe32(&data[0x18 + 0x10 * i]);
        compSize[i]   = readLe32(&data[0x60 + 0x04 * i]);
    }
    uint32_t bssSize = readLe32(&data[0x3C]);

    char hexBuf[65] = {};
    for (int i = 0; i < 32; ++i) std::snprintf(hexBuf + i * 2, 3, "%02x", data[0x40 + i]);
    nso.buildIdHex = hexBuf;

    uint64_t end = 0;
    for (int i = 0; i < 3; ++i) {
        end = std::max<uint64_t>(end, uint64_t(segMemOff[i]) + uint64_t(segSize[i]));
    }
    end = (end + bssSize + 0xFFF) & ~0xFFF;
    nso.image.assign(static_cast<size_t>(end), 0);

    for (int i = 0; i < 3; ++i) {
        bool compressed = ((flags >> i) & 1u) != 0;
        uint32_t rawLen = compressed ? compSize[i] : segSize[i];
        if (uint64_t(segFileOff[i]) + rawLen > data.size()) {
            throw std::runtime_error("NSO segment extends past EOF");
        }
        if (compressed) {
            auto unpacked = decompressLz4Block(&data[segFileOff[i]], rawLen, segSize[i]);
            std::memcpy(&nso.image[segMemOff[i]], unpacked.data(), segSize[i]);
        } else {
            std::memcpy(&nso.image[segMemOff[i]], &data[segFileOff[i]], segSize[i]);
        }
    }

    nso.textOff = segMemOff[0]; nso.textSize = segSize[0];
    nso.roOff   = segMemOff[1]; nso.roSize   = segSize[1];
    nso.dataOff = segMemOff[2]; nso.dataSize = segSize[2];

    // Apply MOD0 dynamic relocations (R_AARCH64_RELATIVE, ABS64, GLOB_DAT, JUMP_SLOT)
    if (nso.image.size() >= 8) {
        uint32_t mod = readLe32(&nso.image[4]);
        if (mod + 0x18 <= nso.image.size() && std::memcmp(&nso.image[mod], "MOD0", 4) == 0) {
            int64_t dyn = int64_t(mod) + readLeI32(&nso.image[mod + 4]);
            int64_t eh0 = int64_t(mod) + readLeI32(&nso.image[mod + 0x10]);
            int64_t eh1 = int64_t(mod) + readLeI32(&nso.image[mod + 0x14]);
            if (eh0 >= 0 && eh1 > eh0 && static_cast<size_t>(eh1) <= nso.image.size()) {
                nso.hasEhHdr = true;
                nso.ehHdrStart = static_cast<uint32_t>(eh0);
                nso.ehHdrEnd   = static_cast<uint32_t>(eh1);
            }
            std::map<uint64_t, uint64_t> tags;
            size_t p = static_cast<size_t>(dyn);
            while (p + 16 <= nso.image.size()) {
                uint64_t t = readLe64(&nso.image[p]);
                uint64_t v = readLe64(&nso.image[p + 8]);
                if (t == 0) break;
                tags[t] = v;
                p += 16;
            }
            uint64_t symtab = tags.count(6) ? tags[6] : 0;
            uint64_t strtab = tags.count(5) ? tags[5] : 0;
            std::vector<std::pair<uint64_t, uint64_t>> rels;
            if (tags.count(7))  rels.emplace_back(tags[7], tags.count(8) ? tags[8] : 0);
            if (tags.count(23)) rels.emplace_back(tags[23], tags.count(2) ? tags[2] : 0);

            for (auto [rStart, rSize] : rels) {
                for (uint64_t o = rStart; o + 24 <= rStart + rSize && o + 24 <= nso.image.size(); o += 24) {
                    uint64_t off    = readLe64(&nso.image[o]);
                    uint64_t info   = readLe64(&nso.image[o + 8]);
                    int64_t  addend = readLeI64(&nso.image[o + 16]);
                    uint32_t typ    = static_cast<uint32_t>(info & 0xFFFFFFFFull);
                    uint32_t sym    = static_cast<uint32_t>(info >> 32);
                    if (off + 8 > nso.image.size()) continue;

                    if (typ == 0x403u) { // R_AARCH64_RELATIVE
                        writeLe64(&nso.image[off], base + static_cast<uint64_t>(addend));
                        nso.relocPtrOffsets.push_back(static_cast<uint32_t>(off));
                    } else if ((typ == 0x101u || typ == 0x401u || typ == 0x402u) && symtab) {
                        uint64_t so = symtab + 24ull * sym;
                        if (so + 24 > nso.image.size()) continue;
                        uint32_t nameOff = readLe32(&nso.image[so]);
                        uint16_t shndx   = uint16_t(nso.image[so + 6]) | (uint16_t(nso.image[so + 7]) << 8);
                        uint64_t val     = readLe64(&nso.image[so + 8]);
                        if (shndx != 0 && val != 0) {
                            writeLe64(&nso.image[off], base + val + static_cast<uint64_t>(addend));
                            nso.relocPtrOffsets.push_back(static_cast<uint32_t>(off));
                        } else if (strtab && strtab + nameOff < nso.image.size()) {
                            const char* sBegin = reinterpret_cast<const char*>(&nso.image[strtab + nameOff]);
                            size_t maxLen = nso.image.size() - static_cast<size_t>(strtab + nameOff);
                            size_t sLen = strnlen(sBegin, maxLen);
                            nso.imports[base + off] = std::string(sBegin, sLen);
                        }
                    }
                }
            }
        }
    }

    return nso;
}

std::vector<uint64_t> discoverFunctions(const NsoImage& nso) {
    uint64_t lo = nso.base + nso.textOff;
    uint64_t hi = lo + (nso.textSize & ~3u);
    size_t nWords = (hi - lo) / 4;

    std::set<uint64_t> starts;
    starts.insert(lo);

    // 1. .eh_frame_hdr binary search FDE starts
    if (nso.hasEhHdr && nso.ehHdrStart + 12 <= nso.image.size()) {
        size_t o = nso.ehHdrStart;
        uint8_t ver = nso.image[o];
        uint8_t ce  = nso.image[o + 2];
        uint8_t te  = nso.image[o + 3];
        if (ver == 1 && ce == 0x03 && te == 0x3B) {
            uint32_t count = readLe32(&nso.image[o + 8]);
            for (uint32_t i = 0; i < count && o + 12 + 8 * (i + 1) <= nso.image.size(); ++i) {
                uint64_t fnAddr = nso.base + o + static_cast<uint64_t>(readLeI32(&nso.image[o + 12 + 8 * i]));
                if (fnAddr >= lo && fnAddr < hi && (fnAddr % 4 == 0)) {
                    starts.insert(fnAddr);
                }
            }
        }
    }

    // 2. Relocated pointers into .text (vtable methods, function pointers)
    for (uint32_t off : nso.relocPtrOffsets) {
        if (off + 8 <= nso.image.size()) {
            uint64_t v = readLe64(&nso.image[off]);
            if (v >= lo && v < hi && (v % 4 == 0)) {
                starts.insert(v);
            }
        }
    }

    // 3. Direct BL call targets
    std::vector<size_t> bIndices;
    bIndices.reserve(nWords / 16);
    for (size_t i = 0; i < nWords; ++i) {
        uint32_t w = readLe32(&nso.image[nso.textOff + i * 4]);
        uint32_t top = w >> 26;
        if (top == 0x25u) { // BL
            uint64_t t = lo + 4ull * i + static_cast<uint64_t>(sx(w & 0x3FFFFFFu, 26) * 4);
            if (t >= lo && t < hi) starts.insert(t);
        } else if (top == 5u) { // B
            bIndices.push_back(i);
        }
    }

    // 4. Inter-procedural tail-call B targets (4-pass fixpoint)
    for (int pass = 0; pass < 4; ++pass) {
        std::vector<uint64_t> srt(starts.begin(), starts.end());
        std::vector<uint64_t> added;
        for (size_t i : bIndices) {
            uint32_t w = readLe32(&nso.image[nso.textOff + i * 4]);
            uint64_t a = lo + 4ull * i;
            uint64_t t = a + static_cast<uint64_t>(sx(w & 0x3FFFFFFu, 26) * 4);
            if (t < lo || t >= hi || starts.count(t)) continue;
            auto it = std::upper_bound(srt.begin(), srt.end(), a);
            size_t j = static_cast<size_t>(it - srt.begin()) - 1;
            uint64_t fs = srt[j];
            uint64_t fe = (j + 1 < srt.size()) ? srt[j + 1] : hi;
            if (!(t >= fs && t < fe)) {
                added.push_back(t);
            }
        }
        if (added.empty()) break;
        starts.insert(added.begin(), added.end());
    }

    return std::vector<uint64_t>(starts.begin(), starts.end());
}

std::string emitFunctionCpp(
    uint64_t start,
    uint64_t end,
    const uint8_t* textBytes,
    uint64_t lo,
    const std::unordered_set<uint64_t>& startSet,
    LiftResult& statsOut
) {
    size_t count = static_cast<size_t>((end - start) / 4);
    std::vector<std::pair<uint64_t, LiftedInsn>> insns;
    insns.reserve(count);

    bool usesBr = false;
    for (uint64_t a = start; a < end; a += 4) {
        uint32_t w = readLe32(textBytes + (a - lo));
        LiftedInsn l = liftA64Instruction(w, a);
        statsOut.instructionCount++;
        if (l.kind == LiftedInsn::Kind::Unimpl) {
            statsOut.unimplCount++;
            char key[32];
            std::snprintf(key, sizeof(key), "UNIMPL op=%02x", (w >> 24) & 0xFFu);
            statsOut.unimplHistogram[key]++;
        } else {
            statsOut.liftedCount++;
        }
        if (l.kind == LiftedInsn::Kind::Br) usesBr = true;
        insns.emplace_back(a, std::move(l));
    }

    std::set<uint64_t> labels;
    for (const auto& [a, l] : insns) {
        if ((l.kind == LiftedInsn::Kind::B || l.kind == LiftedInsn::Kind::Cb) &&
            l.target >= start && l.target < end) {
            labels.insert(l.target);
        }
        if (usesBr &&
            (l.kind == LiftedInsn::Kind::B || l.kind == LiftedInsn::Kind::Cb ||
             l.kind == LiftedInsn::Kind::Ret || l.kind == LiftedInsn::Kind::Br) &&
            a + 4 < end) {
            labels.insert(a + 4);
        }
    }

    auto emitJump = [&](uint64_t t) -> std::string {
        char buf[96];
        if (t >= start && t < end) {
            std::snprintf(buf, sizeof(buf), "goto L_%" PRIx64 ";", t);
        } else if (startSet.count(t)) {
            std::snprintf(buf, sizeof(buf), "f_%" PRIx64 "(c); return;", t);
        } else {
            std::snprintf(buf, sizeof(buf), "rt_call(c, 0x%" PRIx64 "ull); return;", t);
        }
        return buf;
    };

    std::ostringstream out;
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "void f_%" PRIx64 "(Ctx& c) {\n", start);
    out << hdr;

    for (const auto& [a, l] : insns) {
        if (labels.count(a)) {
            char lbl[48];
            std::snprintf(lbl, sizeof(lbl), "L_%" PRIx64 ":;\n", a);
            out << lbl;
        }
        switch (l.kind) {
            case LiftedInsn::Kind::Seq:
            case LiftedInsn::Kind::Unimpl:
                for (const auto& line : l.lines) out << line << "\n";
                break;
            case LiftedInsn::Kind::B:
                out << emitJump(l.target) << "\n";
                break;
            case LiftedInsn::Kind::Cb:
                out << "if (" << l.cond << ") { " << emitJump(l.target) << " }\n";
                break;
            case LiftedInsn::Kind::Bl: {
                char callBuf[128];
                if (startSet.count(l.target)) {
                    std::snprintf(callBuf, sizeof(callBuf), "c.x[30] = 0x%" PRIx64 "ull; f_%" PRIx64 "(c);\n", a + 4, l.target);
                } else {
                    std::snprintf(callBuf, sizeof(callBuf), "c.x[30] = 0x%" PRIx64 "ull; rt_call(c, 0x%" PRIx64 "ull);\n", a + 4, l.target);
                }
                out << callBuf;
                break;
            }
            case LiftedInsn::Kind::Ret:
                out << "return;\n";
                break;
            case LiftedInsn::Kind::Br: {
                out << "{ uint64_t t = c.x[" << l.reg << "]; switch (t) { ";
                for (uint64_t t : labels) {
                    char caseBuf[64];
                    std::snprintf(caseBuf, sizeof(caseBuf), "case 0x%" PRIx64 "ull: goto L_%" PRIx64 "; ", t, t);
                    out << caseBuf;
                }
                out << "default: rt_call(c, t); return; } }\n";
                break;
            }
        }
    }

    auto lastKind = insns.empty() ? LiftedInsn::Kind::Ret : insns.back().second.kind;
    if (lastKind != LiftedInsn::Kind::B &&
        lastKind != LiftedInsn::Kind::Ret &&
        lastKind != LiftedInsn::Kind::Br) {
        char tailBuf[96];
        if (startSet.count(end)) {
            std::snprintf(tailBuf, sizeof(tailBuf), "f_%" PRIx64 "(c);\n", end);
        } else {
            std::snprintf(tailBuf, sizeof(tailBuf), "RT_UNIMPL(c, 0x%" PRIx64 "ull, 0u);\n", end);
        }
        out << tailBuf;
    }
    out << "}\n";
    return out.str();
}

bool fileExistsNonEmpty(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && st.st_size > 0;
}

void writeAtomicText(const std::string& targetPath, const std::string& content) {
    std::string tmp = targetPath + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    std::rename(tmp.c_str(), targetPath.c_str());
}

} // namespace

LiftResult liftNsoToCppProject(
    const std::string& nsoPath,
    const std::string& outDir,
    uint64_t baseAddr,
    int funcsPerFile,
    const LiftProgressFn& progress
) {
    LiftResult res;
    res.baseAddr = baseAddr;
    if (funcsPerFile <= 0) funcsPerFile = 400;

    try {
        if (progress && !progress(2, "Unpacking NSO0 & applying MOD0 relocations...")) {
            res.cancelled = true;
            return res;
        }

        NsoImage nso = loadAndRelocateNso(nsoPath, baseAddr);
        res.buildIdHex = nso.buildIdHex;
        res.imageBytes = nso.image.size();

        mkdir(outDir.c_str(), 0755);
        std::string srcDir = outDir + "/src";
        mkdir(srcDir.c_str(), 0755);

        // Save relocated flat guest image.bin for runtime loading
        {
            std::string imgPath = outDir + "/image.bin";
            std::string tmpImg = imgPath + ".tmp";
            std::ofstream f(tmpImg, std::ios::binary | std::ios::trunc);
            f.write(reinterpret_cast<const char*>(nso.image.data()), static_cast<std::streamsize>(nso.image.size()));
            f.close();
            std::rename(tmpImg.c_str(), imgPath.c_str());
        }

        if (progress && !progress(8, "Discovering AArch64 function boundaries...")) {
            res.cancelled = true;
            return res;
        }

        std::vector<uint64_t> starts = discoverFunctions(nso);
        res.functionCount = starts.size();
        std::unordered_set<uint64_t> startSet(starts.begin(), starts.end());

        uint64_t lo = nso.base + nso.textOff;
        uint64_t hi = lo + (nso.textSize & ~3u);
        const uint8_t* textPtr = nso.image.data() + nso.textOff;

        size_t totalChunks = (starts.size() + static_cast<size_t>(funcsPerFile) - 1) / static_cast<size_t>(funcsPerFile);
        res.chunkFileCount = totalChunks;

        for (size_t part = 0; part < totalChunks; ++part) {
            char partName[64];
            std::snprintf(partName, sizeof(partName), "%s/part_%04zu.cpp", srcDir.c_str(), part);

            size_t beginIdx = part * static_cast<size_t>(funcsPerFile);
            size_t endIdx = std::min(starts.size(), beginIdx + static_cast<size_t>(funcsPerFile));

            // Always accumulate stats, even if skipping disk write on resume
            bool alreadyWritten = fileExistsNonEmpty(partName);
            std::ostringstream cppBody;
            if (!alreadyWritten) {
                cppBody << "#include \"botw_rt.h\"\n#include \"functions.h\"\n\n";
            }

            for (size_t idx = beginIdx; idx < endIdx; ++idx) {
                uint64_t s = starts[idx];
                uint64_t e = (idx + 1 < starts.size()) ? starts[idx + 1] : hi;
                std::string fnCode = emitFunctionCpp(s, e, textPtr, lo, startSet, res);
                if (!alreadyWritten) {
                    cppBody << fnCode << "\n";
                }
            }

            if (!alreadyWritten) {
                writeAtomicText(partName, cppBody.str());
            }

            int pct = 10 + static_cast<int>(((part + 1) * 85) / std::max<size_t>(1, totalChunks));
            if (progress && !progress(pct, "Lifted chunk " + std::to_string(part + 1) + "/" + std::to_string(totalChunks) +
                                           " (" + std::to_string(endIdx) + "/" + std::to_string(starts.size()) + " functions)")) {
                res.cancelled = true;
                return res;
            }
        }

        // Write functions.h
        {
            std::ostringstream hdr;
            hdr << "#pragma once\n#include \"botw_rt.h\"\n";
            for (uint64_t s : starts) {
                char line[64];
                std::snprintf(line, sizeof(line), "void f_%" PRIx64 "(Ctx& c);\n", s);
                hdr << line;
            }
            writeAtomicText(srcDir + "/functions.h", hdr.str());
        }

        // Write table.cpp
        {
            std::ostringstream tbl;
            tbl << "#include \"botw_rt.h\"\n#include \"functions.h\"\nvoid rt_register_all() {\n";
            for (uint64_t s : starts) {
                char line[96];
                std::snprintf(line, sizeof(line), "  rt_register(0x%" PRIx64 "ull, f_%" PRIx64 ");\n", s, s);
                tbl << line;
            }
            tbl << "}\n";
            writeAtomicText(srcDir + "/table.cpp", tbl.str());
        }

        // Write imports.txt
        {
            std::ostringstream imp;
            for (const auto& [addr, name] : nso.imports) {
                char line[32];
                std::snprintf(line, sizeof(line), "0x%" PRIx64 " ", addr);
                imp << line << name << "\n";
            }
            writeAtomicText(outDir + "/imports.txt", imp.str());
        }

        // Keep a durable report beside generated sources so users can distinguish
        // successful translation from unsupported instructions and later build failures.
        {
            std::ostringstream report;
            report << "ARM Recomp Launcher NSO -> C++ lift report\n";
            report << "Build ID: " << res.buildIdHex << "\n";
            report << "Guest base: " << hexAddr(res.baseAddr) << "\n";
            report << "Relocated image bytes: " << res.imageBytes << "\n";
            report << "Discovered functions: " << res.functionCount << "\n";
            report << "C++ source chunks: " << res.chunkFileCount << "\n";
            report << "Instructions decoded: " << res.instructionCount << "\n";
            report << "Instructions lifted: " << res.liftedCount << "\n";
            report << "Unsupported instructions: " << res.unimplCount << "\n";
            const double coverage = res.instructionCount == 0 ? 0.0 :
                (100.0 * static_cast<double>(res.liftedCount) / static_cast<double>(res.instructionCount));
            char coverageText[32];
            std::snprintf(coverageText, sizeof(coverageText), "%.2f%%", coverage);
            report << "Decoder coverage (not runtime correctness): " << coverageText << "\n\n";
            report << "Unsupported opcode groups:\n";
            for (const auto& item : res.unimplHistogram) {
                report << "  " << item.first << ": " << item.second << "\n";
            }
            report << "\nGenerated outputs:\n";
            report << "  image.bin\n  src/functions.h\n  src/table.cpp\n  src/part_*.cpp\n  imports.txt\n";
            report << "\nIMPORTANT: generated C++ is not compiled by this operation.\n";
            report << "A high decoder coverage percentage does not prove semantic correctness or game compatibility.\n";
            writeAtomicText(outDir + "/LIFT-REPORT.txt", report.str());
        }

        if (progress) {
            progress(100, "Lifted " + std::to_string(res.functionCount) + " functions (" +
                          std::to_string(res.liftedCount) + "/" + std::to_string(res.instructionCount) + " insns).");
        }
        res.ok = true;
        return res;

    } catch (const std::exception& e) {
        res.error = e.what();
        return res;
    }
}

} // namespace recomp
