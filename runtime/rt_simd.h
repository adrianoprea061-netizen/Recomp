// FP / Advanced SIMD helpers used by lifted code. Included at the end of botw_rt.h.
// Semantics follow AArch64 defaults (FPCR = 0: round-to-nearest-even, no flush-to-zero, NaNs propagate).
#pragma once

// ---- register access -------------------------------------------------------------------------
template <class T> static inline T rt_vget(const Ctx& c, int r, int i = 0) { T v; memcpy(&v, c.vr[r] + i * sizeof(T), sizeof v); return v; }
template <class T> static inline void rt_vput(uint8_t* d, int i, T v) { memcpy(d + i * sizeof(T), &v, sizeof v); }
// Scalar write: upper bits of the 128-bit register are cleared.
template <class T> static inline void rt_fset(Ctx& c, int r, T v) { memset(c.vr[r], 0, 16); memcpy(c.vr[r], &v, sizeof v); }
static inline void rt_vld(Ctx& c, int r, uint64_t a, int n) { uint8_t t[16] = {}; memcpy(t, g_mem + a, n); memcpy(c.vr[r], t, 16); }
static inline void rt_vst(const Ctx& c, int r, uint64_t a, int n) { memcpy(g_mem + a, c.vr[r], n); }

// ---- scalar FP ---------------------------------------------------------------------------------
template <class T> static inline T rt_fmax(T a, T b) {
    if (a != a || b != b) return std::numeric_limits<T>::quiet_NaN();
    if (a == b) return std::signbit(a) ? b : a;       // +0 > -0
    return a > b ? a : b;
}
template <class T> static inline T rt_fmin(T a, T b) {
    if (a != a || b != b) return std::numeric_limits<T>::quiet_NaN();
    if (a == b) return std::signbit(a) ? a : b;
    return a < b ? a : b;
}
template <class T> static inline T rt_fmaxnm(T a, T b) { if (a != a && b == b) return b; if (b != b && a == a) return a; return rt_fmax(a, b); }
template <class T> static inline T rt_fminnm(T a, T b) { if (a != a && b == b) return b; if (b != b && a == a) return a; return rt_fmin(a, b); }

template <class T> static inline void rt_fcmp(Ctx& c, T a, T b) {
    if (a != a || b != b) { c.n = 0; c.z = 0; c.c = 1; c.v = 1; }
    else if (a == b)      { c.n = 0; c.z = 1; c.c = 1; c.v = 0; }
    else if (a < b)       { c.n = 1; c.z = 0; c.c = 0; c.v = 0; }
    else                  { c.n = 0; c.z = 0; c.c = 1; c.v = 0; }
}

enum { RT_RM_N = 0, RT_RM_P = 1, RT_RM_M = 2, RT_RM_Z = 3, RT_RM_A = 4 };
static inline double rt_round(double x, int m) {
    switch (m) {
        case RT_RM_N: return std::nearbyint(x);
        case RT_RM_P: return std::ceil(x);
        case RT_RM_M: return std::floor(x);
        case RT_RM_Z: return std::trunc(x);
        default:      return std::round(x);
    }
}
// Saturating double -> integer (x already rounded). NaN -> 0, like FCVT*.
template <class I> static inline I rt_f2i(double x) {
    if (x != x) return 0;
    if (x >= (double)std::numeric_limits<I>::max()) return std::numeric_limits<I>::max();
    if (x <= (double)std::numeric_limits<I>::min()) return std::numeric_limits<I>::min();
    return (I)x;
}

// ---- vector helpers ----------------------------------------------------------------------------
enum { VADD, VSUB, VMUL, VAND, VBIC, VORR, VORN, VEOR, VCMEQ, VCMGT, VCMGE, VCMHI, VCMHS, VCMTST,
       VSMAX, VSMIN, VUMAX, VUMIN };
template <class U, int OP> static inline U rt_vint(U a, U b) {
    typedef typename std::make_signed<U>::type S;
    const U ones = (U)~(U)0;
    switch (OP) {
        case VADD: return (U)(a + b);
        case VSUB: return (U)(a - b);
        case VMUL: return (U)(a * b);
        case VAND: return (U)(a & b);
        case VBIC: return (U)(a & ~b);
        case VORR: return (U)(a | b);
        case VORN: return (U)(a | ~b);
        case VEOR: return (U)(a ^ b);
        case VCMEQ: return a == b ? ones : 0;
        case VCMGT: return (S)a > (S)b ? ones : 0;
        case VCMGE: return (S)a >= (S)b ? ones : 0;
        case VCMHI: return a > b ? ones : 0;
        case VCMHS: return a >= b ? ones : 0;
        case VCMTST: return (a & b) ? ones : 0;
        case VSMAX: return (S)a > (S)b ? a : b;
        case VSMIN: return (S)a < (S)b ? a : b;
        case VUMAX: return a > b ? a : b;
        default:    return a < b ? a : b;   // VUMIN
    }
}
template <class U, int OP> static inline void rt_vbin_i(Ctx& c, int rd, int rn, int rm, int bytes) {
    uint8_t t[16] = {}; const int lanes = bytes / (int)sizeof(U);
    for (int i = 0; i < lanes; i++) rt_vput<U>(t, i, rt_vint<U, OP>(rt_vget<U>(c, rn, i), rt_vget<U>(c, rm, i)));
    memcpy(c.vr[rd], t, 16);
}
// BSL / BIT / BIF operate on the whole register (64 or 128 bits).
static inline void rt_vbitsel(Ctx& c, int kind, int rd, int rn, int rm, int bytes) {
    uint8_t t[16] = {};
    for (int i = 0; i < bytes; i++) {
        uint8_t d = c.vr[rd][i], n = c.vr[rn][i], m = c.vr[rm][i];
        t[i] = kind == 0 ? (uint8_t)((d & n) | (~d & m))      // BSL: d selects between n and m
             : kind == 1 ? (uint8_t)((n & m) | (d & ~m))      // BIT: insert n where m = 1
                         : (uint8_t)((n & ~m) | (d & m));     // BIF: insert n where m = 0
    }
    memcpy(c.vr[rd], t, 16);
}

enum { VFADD, VFSUB, VFMUL, VFDIV, VFMAX, VFMIN, VFMAXNM, VFMINNM, VFCMEQ, VFCMGE, VFCMGT, VFABD, VFMLA, VFMLS };
template <class F> struct rt_mask { typedef typename std::conditional<sizeof(F) == 4, uint32_t, uint64_t>::type type; };
template <class F, int OP> static inline void rt_vbin_f(Ctx& c, int rd, int rn, int rm, int bytes, int rm_lane = -1) {
    typedef typename rt_mask<F>::type M;
    uint8_t t[16] = {}; const int lanes = bytes / (int)sizeof(F);
    for (int i = 0; i < lanes; i++) {
        F a = rt_vget<F>(c, rn, i), b = rt_vget<F>(c, rm, rm_lane < 0 ? i : rm_lane), r = 0;
        switch (OP) {
            case VFADD: r = a + b; break;
            case VFSUB: r = a - b; break;
            case VFMUL: r = a * b; break;
            case VFDIV: r = a / b; break;
            case VFMAX: r = rt_fmax<F>(a, b); break;
            case VFMIN: r = rt_fmin<F>(a, b); break;
            case VFMAXNM: r = rt_fmaxnm<F>(a, b); break;
            case VFMINNM: r = rt_fminnm<F>(a, b); break;
            case VFABD: r = std::fabs(a - b); break;
            case VFMLA: r = std::fma(a, b, rt_vget<F>(c, rd, i)); break;
            case VFMLS: r = std::fma(-a, b, rt_vget<F>(c, rd, i)); break;
            default: {
                bool k = OP == VFCMEQ ? a == b : OP == VFCMGE ? a >= b : a > b;
                rt_vput<M>(t, i, k ? (M)~(M)0 : (M)0);
                continue;
            }
        }
        rt_vput<F>(t, i, r);
    }
    memcpy(c.vr[rd], t, 16);
}

enum { VUNOT, VUABS, VUNEG, VUFABS, VUFNEG, VUFSQRT, VUSCVTF, VUUCVTF, VUFCVTZS, VUFCVTZU };
template <class U, int OP> static inline void rt_vun(Ctx& c, int rd, int rn, int bytes) {
    typedef typename std::make_signed<U>::type S;
    typedef typename std::conditional<sizeof(U) == 4, float, double>::type F;
    uint8_t t[16] = {}; const int lanes = bytes / (int)sizeof(U);
    for (int i = 0; i < lanes; i++) {
        U a = rt_vget<U>(c, rn, i);
        switch (OP) {
            case VUNOT: rt_vput<U>(t, i, (U)~a); break;
            case VUABS: rt_vput<U>(t, i, (S)a < 0 ? (U)(0 - a) : a); break;
            case VUNEG: rt_vput<U>(t, i, (U)(0 - a)); break;
            case VUFABS: rt_vput<F>(t, i, std::fabs(rt_vget<F>(c, rn, i))); break;
            case VUFNEG: rt_vput<F>(t, i, -rt_vget<F>(c, rn, i)); break;
            case VUFSQRT: rt_vput<F>(t, i, std::sqrt(rt_vget<F>(c, rn, i))); break;
            case VUSCVTF: rt_vput<F>(t, i, (F)(S)a); break;
            case VUUCVTF: rt_vput<F>(t, i, (F)a); break;
            case VUFCVTZS: rt_vput<S>(t, i, rt_f2i<S>(std::trunc((double)rt_vget<F>(c, rn, i)))); break;
            default:       rt_vput<U>(t, i, rt_f2i<U>(std::trunc((double)rt_vget<F>(c, rn, i)))); break;
        }
    }
    memcpy(c.vr[rd], t, 16);
}

template <class U> static inline void rt_vdup(Ctx& c, int rd, U v, int bytes) {
    uint8_t t[16] = {}; for (int i = 0; i < bytes / (int)sizeof(U); i++) rt_vput<U>(t, i, v);
    memcpy(c.vr[rd], t, 16);
}
// mode: 0 = replace (MOVI/MVNI/FMOV), 1 = ORR, 2 = BIC
static inline void rt_vimm(Ctx& c, int rd, uint64_t p, int bytes, int mode) {
    uint8_t t[16] = {}; memcpy(t, &p, 8); if (bytes == 16) memcpy(t + 8, &p, 8);
    if (mode == 0) { memcpy(c.vr[rd], t, 16); return; }
    for (int i = 0; i < bytes; i++) c.vr[rd][i] = mode == 1 ? (uint8_t)(c.vr[rd][i] | t[i]) : (uint8_t)(c.vr[rd][i] & ~t[i]);
}

enum { VZIP1, VZIP2, VUZP1, VUZP2, VTRN1, VTRN2 };
template <class U, int K> static inline void rt_vperm(Ctx& c, int rd, int rn, int rm, int bytes) {
    uint8_t t[16] = {}; const int L = bytes / (int)sizeof(U), H = L / 2;
    for (int i = 0; i < L; i++) {
        int src_m = 0, idx = 0;
        switch (K) {
            case VZIP1: src_m = i & 1; idx = i / 2; break;
            case VZIP2: src_m = i & 1; idx = i / 2 + H; break;
            case VUZP1: src_m = i >= H; idx = 2 * (i % H); break;
            case VUZP2: src_m = i >= H; idx = 2 * (i % H) + 1; break;
            case VTRN1: src_m = i & 1; idx = i & ~1; break;
            default:    src_m = i & 1; idx = i | 1; break;
        }
        rt_vput<U>(t, i, rt_vget<U>(c, src_m ? rm : rn, idx));
    }
    memcpy(c.vr[rd], t, 16);
}
static inline void rt_vext(Ctx& c, int rd, int rn, int rm, int bytes, int imm) {
    uint8_t cat[32], t[16] = {};
    memcpy(cat, c.vr[rn], bytes); memcpy(cat + bytes, c.vr[rm], bytes);
    memcpy(t, cat + imm, bytes);
    memcpy(c.vr[rd], t, 16);
}

// Shifts by immediate. KIND: 0 SHL, 1 USHR, 2 SSHR
template <class U, int KIND> static inline void rt_vshift(Ctx& c, int rd, int rn, int sh, int bytes) {
    typedef typename std::make_signed<U>::type S;
    uint8_t t[16] = {}; const int lanes = bytes / (int)sizeof(U); const int bits = 8 * (int)sizeof(U);
    for (int i = 0; i < lanes; i++) {
        U a = rt_vget<U>(c, rn, i), r;
        if (KIND == 0) r = (U)(a << sh);
        else if (KIND == 1) r = sh >= bits ? (U)0 : (U)(a >> sh);
        else r = (U)((S)a >> (sh >= bits ? bits - 1 : sh));
        rt_vput<U>(t, i, r);
    }
    memcpy(c.vr[rd], t, 16);
}
// SSHLL / USHLL (SXTL / UXTL when sh == 0): widen the low (or high, "2" form) half.
template <class Us, class Ud, bool SGN> static inline void rt_vshll(Ctx& c, int rd, int rn, int sh, bool hi) {
    typedef typename std::make_signed<Us>::type Ss;
    uint8_t t[16] = {}; const int lanes = 8 / (int)sizeof(Us);
    for (int i = 0; i < lanes; i++) {
        Us a; memcpy(&a, c.vr[rn] + (hi ? 8 : 0) + i * sizeof(Us), sizeof a);
        Ud w = SGN ? (Ud)(typename std::make_signed<Ud>::type)(Ss)a : (Ud)a;
        rt_vput<Ud>(t, i, (Ud)(w << sh));
    }
    memcpy(c.vr[rd], t, 16);
}
