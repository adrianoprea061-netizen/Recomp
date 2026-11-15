"""Scalar FP and Advanced SIMD (NEON) subset of AArch64 -> C++.

Anything not recognised returns None so the caller falls back to an RT_UNIMPL trap and the
recompiler's "not yet lifted" statistics still show exactly what is left.
Imported at the bottom of a64.py (circular by design: import a64 first, never this module first).
"""
from .a64 import L, seq, unimpl, R, W, U, sx, extend, M64

FT = {0: "float", 1: "double"}
UT = {0: "uint8_t", 1: "uint16_t", 2: "uint32_t", 3: "uint64_t"}
ST = {0: "int8_t", 1: "int16_t", 2: "int32_t", 3: "int64_t"}


def _base(rn):
    return "c.sp" if rn == 31 else f"c.x[{rn}]"


def vfp_expand_imm(imm8, double):
    sign = (imm8 >> 7) & 1
    b6 = (imm8 >> 6) & 1
    low = imm8 & 0x3F
    if double:
        return (sign << 63) | ((b6 ^ 1) << 62) | ((0xFF if b6 else 0) << 54) | (low << 48)
    return (sign << 31) | ((b6 ^ 1) << 30) | ((0x1F if b6 else 0) << 25) | (low << 19)


# ------------------------------------------------------------------------------------------------
# scalar floating point
# ------------------------------------------------------------------------------------------------
def _scalar_fp(w, pc, rd, rn, rm):
    typ = (w >> 22) & 3
    sf = w >> 31

    # 3-source: fmadd/fmsub/fnmadd/fnmsub
    if (w & 0xFF000000) == 0x1F000000:
        if typ > 1:
            return unimpl(w, pc, "fp16")
        T = FT[typ]
        o1, o0, ra = (w >> 21) & 1, (w >> 15) & 1, (w >> 10) & 31
        a, n, m = (f"rt_vget<{T}>(c,{x})" for x in (ra, rn, rm))
        e = {(0, 0): f"std::fma({n}, {m}, {a})", (0, 1): f"std::fma(-{n}, {m}, {a})",
             (1, 0): f"std::fma(-{n}, {m}, -{a})", (1, 1): f"std::fma({n}, {m}, -{a})"}[(o1, o0)]
        return seq(f"rt_fset<{T}>(c,{rd},{e});", mn=("fmadd", "fmsub", "fnmadd", "fnmsub")[o1 * 2 + o0])

    if (w & 0x7F000000) != 0x1E000000:
        return None

    if not (w >> 21) & 1:   # fixed-point <-> FP conversions
        rmode, opc, fbits = (w >> 19) & 3, (w >> 16) & 7, 64 - ((w >> 10) & 63)
        if typ > 1 or (not sf and fbits > 32):
            return unimpl(w, pc, "fp_fixed")
        T = FT[typ]
        if rmode == 0 and opc in (2, 3):
            src = f"(int64_t)(int32_t){R(rn, False)}" if (opc == 2 and not sf) else \
                  f"(int64_t){R(rn, True)}" if opc == 2 else f"(double){R(rn, sf)}"
            if opc == 2:
                return seq(f"rt_fset<{T}>(c,{rd},({T})std::ldexp((double)({src}), -{fbits}));", mn="scvtf_fix")
            return seq(f"rt_fset<{T}>(c,{rd},({T})std::ldexp((double){R(rn, sf)}, -{fbits}));", mn="ucvtf_fix")
        if rmode == 3 and opc in (0, 1):
            x = f"std::trunc(std::ldexp((double)rt_vget<{T}>(c,{rn}), {fbits}))"
            I = ("int64_t" if sf else "int32_t") if opc == 0 else ("uint64_t" if sf else "uint32_t")
            return seq(W(rd, sf, f"(uint64_t)rt_f2i<{I}>({x})"), mn="fcvtz_fix")
        return unimpl(w, pc, "fp_fixed")

    b1110 = (w >> 10) & 3
    if b1110 == 0:
        if ((w >> 10) & 0x3F) == 0:                        # FP <-> integer
            rmode, opc = (w >> 19) & 3, (w >> 16) & 7
            if typ == 3:
                return unimpl(w, pc, "fp16")
            if typ == 2:                                   # FMOV Xd, Vn.D[1] / Vd.D[1], Xn
                if sf and rmode == 1 and opc == 6:
                    return seq(W(rd, True, f"rt_vget<uint64_t>(c,{rn},1)"), mn="fmov_x_hi")
                if sf and rmode == 1 and opc == 7:
                    return seq(f"rt_vput<uint64_t>(c.vr[{rd}],1,{R(rn, True)});", mn="fmov_hi_x")
                return unimpl(w, pc, "fp_int")
            T = FT[typ]
            if rmode == 0 and opc in (2, 3):
                if opc == 2:
                    s = f"(int64_t){R(rn, True)}" if sf else f"(int64_t)(int32_t){R(rn, False)}"
                else:
                    s = f"(uint64_t){R(rn, True)}" if sf else f"(uint64_t)(uint32_t){R(rn, False)}"
                return seq(f"rt_fset<{T}>(c,{rd},({T})({s}));", mn="scvtf" if opc == 2 else "ucvtf")
            if opc in (0, 1, 4, 5) and (rmode == 0 or (opc < 2 and rmode)):
                mode = "RT_RM_A" if opc >= 4 else {0: "RT_RM_N", 1: "RT_RM_P", 2: "RT_RM_M", 3: "RT_RM_Z"}[rmode]
                signed = opc in (0, 4)
                I = ("int64_t" if sf else "int32_t") if signed else ("uint64_t" if sf else "uint32_t")
                x = f"rt_round((double)rt_vget<{T}>(c,{rn}), {mode})"
                return seq(W(rd, sf, f"(uint64_t)rt_f2i<{I}>({x})"), mn="fcvt_int")
            if rmode == 0 and opc == 6 and typ == (1 if sf else 0):
                return seq(W(rd, sf, f"rt_vget<{'uint64_t' if sf else 'uint32_t'}>(c,{rn})"), mn="fmov_x")
            if rmode == 0 and opc == 7 and typ == (1 if sf else 0):
                U_ = "uint64_t" if sf else "uint32_t"
                return seq(f"rt_fset<{U_}>(c,{rd},({U_}){R(rn, sf)});", mn="fmov_f")
            return unimpl(w, pc, "fp_int")
        if ((w >> 10) & 0x1F) == 0x10:                    # 1-source
            op = (w >> 15) & 0x3F
            if typ == 3:
                return unimpl(w, pc, "fp16")
            T = FT[typ]
            x = f"rt_vget<{T}>(c,{rn})"
            if op == 0:
                return seq(f"rt_fset<{T}>(c,{rd},{x});", mn="fmov")
            if op == 1:
                return seq(f"rt_fset<{T}>(c,{rd},std::fabs({x}));", mn="fabs")
            if op == 2:
                return seq(f"rt_fset<{T}>(c,{rd},-{x});", mn="fneg")
            if op == 3:
                return seq(f"rt_fset<{T}>(c,{rd},std::sqrt({x}));", mn="fsqrt")
            if op in (4, 5):
                dst = "float" if op == 4 else "double"
                if typ > 1 or FT[typ] == dst:
                    return unimpl(w, pc, "fcvt")
                return seq(f"rt_fset<{dst}>(c,{rd},({dst}){x});", mn="fcvt")
            if 8 <= op <= 15 and op != 13:
                m = {8: "RT_RM_N", 9: "RT_RM_P", 10: "RT_RM_M", 11: "RT_RM_Z", 12: "RT_RM_A", 14: "RT_RM_N", 15: "RT_RM_N"}[op]
                return seq(f"rt_fset<{T}>(c,{rd},({T})rt_round((double){x}, {m}));", mn="frint")
            return unimpl(w, pc, "fp1")
        if ((w >> 10) & 0xF) == 8 and ((w >> 14) & 3) == 0:   # FCMP / FCMPE
            if typ > 1:
                return unimpl(w, pc, "fp16")
            T = FT[typ]
            b = f"({T})0" if (w >> 3) & 1 else f"rt_vget<{T}>(c,{rm})"
            return seq(f"rt_fcmp<{T}>(c, rt_vget<{T}>(c,{rn}), {b});", mn="fcmp")
        if ((w >> 10) & 7) == 4 and ((w >> 5) & 31) == 0:      # FMOV immediate
            if typ > 1:
                return unimpl(w, pc, "fp16")
            imm8 = (w >> 13) & 0xFF
            if typ == 1:
                return seq(f"rt_fset<uint64_t>(c,{rd},0x{vfp_expand_imm(imm8, True):x}ull);", mn="fmov_imm")
            return seq(f"rt_fset<uint32_t>(c,{rd},0x{vfp_expand_imm(imm8, False):x}u);", mn="fmov_imm")
        return unimpl(w, pc, "fp_misc")

    if typ > 1:
        return unimpl(w, pc, "fp16")
    T = FT[typ]
    a, b = f"rt_vget<{T}>(c,{rn})", f"rt_vget<{T}>(c,{rm})"
    if b1110 == 2:                                          # 2-source
        op = (w >> 12) & 15
        e = {0: f"{a} * {b}", 1: f"{a} / {b}", 2: f"{a} + {b}", 3: f"{a} - {b}",
             4: f"rt_fmax<{T}>({a}, {b})", 5: f"rt_fmin<{T}>({a}, {b})",
             6: f"rt_fmaxnm<{T}>({a}, {b})", 7: f"rt_fminnm<{T}>({a}, {b})", 8: f"-({a} * {b})"}.get(op)
        if e is None:
            return unimpl(w, pc, "fp2")
        name = {0: "fmul", 1: "fdiv", 2: "fadd", 3: "fsub", 4: "fmax", 5: "fmin", 6: "fmaxnm", 7: "fminnm", 8: "fnmul"}[op]
        return seq(f"rt_fset<{T}>(c,{rd},({T})({e}));", mn=name)
    cond = (w >> 12) & 15
    if b1110 == 3:                                          # FCSEL
        return seq(f"rt_fset<{T}>(c,{rd},rt_cond(c,{cond}) ? {a} : {b});", mn="fcsel")
    nzcv = w & 15                                           # FCCMP / FCCMPE
    fl = f"c.n = {(nzcv >> 3) & 1}; c.z = {(nzcv >> 2) & 1}; c.c = {(nzcv >> 1) & 1}; c.v = {nzcv & 1};"
    return seq(f"if (rt_cond(c,{cond})) rt_fcmp<{T}>(c, {a}, {b}); else {{ {fl} }}", mn="fccmp")


# ------------------------------------------------------------------------------------------------
# FP / SIMD loads and stores
# ------------------------------------------------------------------------------------------------
def _fp_ldst(w, pc, rd, rn, rm):
    g = (w >> 24) & 0x3F
    if g == 0x1C:                                           # LDR (literal), SIMD&FP
        opc = w >> 30
        if opc == 3:
            return unimpl(w, pc, "ldr_lit_simd")
        a = (pc + sx((w >> 5) & 0x7FFFF, 19) * 4) & M64
        return seq(f"rt_vld(c,{rd},0x{a:x}ull,{4 << opc});", mn="ldr_lit_simd")
    if (w >> 27) & 7 == 5 and (w >> 26) & 1 and not (w >> 25) & 1:   # LDP / STP, SIMD&FP (bit 25 = 0 => load/store class)
        opc, Lb, ptype = w >> 30, (w >> 22) & 1, (w >> 23) & 7
        if opc == 3:
            return unimpl(w, pc, "ldp_simd")
        n = 4 << opc
        off = sx((w >> 15) & 0x7F, 7) * n
        rt2 = (w >> 10) & 31
        base = _base(rn)
        op = "rt_vld(c,%d,a,%d); rt_vld(c,%d,a+%d,%d);" % (rd, n, rt2, n, n) if Lb else \
             "rt_vst(c,%d,a,%d); rt_vst(c,%d,a+%d,%d);" % (rd, n, rt2, n, n)
        o = U(off & M64, True)
        if ptype == 1:
            return seq(f"uint64_t a = {base};", op, f"{base} = a + {o};", mn="ldp_simd")
        if ptype == 3:
            return seq(f"uint64_t a = {base} + {o};", f"{base} = a;", op, mn="ldp_simd")
        return seq(f"uint64_t a = {base} + {o};", op, mn="ldp_simd")
    if g in (0x3C, 0x3D):                                   # single register
        size, opc = w >> 30, (w >> 22) & 3
        if (opc >> 1) and size != 0:
            return unimpl(w, pc, "ldst_simd")
        n = 16 if (opc >> 1) else 1 << size
        scale = 4 if (opc >> 1) else size
        Lb = opc & 1
        base = _base(rn)
        acc = f"rt_vld(c,{rd},a,{n});" if Lb else f"rt_vst(c,{rd},a,{n});"
        if g == 0x3D:
            return seq(f"uint64_t a = {base} + {((w >> 10) & 0xFFF) << scale}ull;", acc, mn="ldst_simd")
        if not (w >> 21) & 1:
            simm, m = sx((w >> 12) & 0x1FF, 9), (w >> 10) & 3
            o = U(simm & M64, True)
            if m == 1:
                return seq(f"uint64_t a = {base};", acc, f"{base} = a + {o};", mn="ldst_simd")
            if m == 3:
                return seq(f"uint64_t a = {base} + {o};", f"{base} = a;", acc, mn="ldst_simd")
            return seq(f"uint64_t a = {base} + {o};", acc, mn="ldst_simd")
        if (w >> 10) & 3 == 2:
            opt, s = (w >> 13) & 7, (w >> 12) & 1
            if opt not in (2, 3, 6, 7):
                return unimpl(w, pc, "ldst_simd")
            ext = extend(rm, opt, scale if s else 0)
            return seq(f"uint64_t a = {base} + {ext};", acc, mn="ldst_simd")
    # LD1 / ST1 (multiple structures, 1-4 registers, no interleave), with optional post-index
    if (w & 0xBF200000) == 0x0C000000:
        post = (w >> 23) & 1
        if not post and ((w >> 16) & 31):
            return None
        nregs = {7: 1, 10: 2, 6: 3, 2: 4}.get((w >> 12) & 15)
        if nregs is None:
            return unimpl(w, pc, "ldn")
        nb = 16 if (w >> 30) & 1 else 8
        Lb = (w >> 22) & 1
        base = _base(rn)
        ops = [("rt_vld(c,%d,a+%d,%d);" if Lb else "rt_vst(c,%d,a+%d,%d);") % ((rd + i) & 31, i * nb, nb) for i in range(nregs)]
        out = [f"uint64_t a = {base};", *ops]
        if post:
            out.append(f"{base} = a + {nregs * nb if rm == 31 else R(rm, True)};")
        return seq(*out, mn="ld1_st1")
    return None


# ------------------------------------------------------------------------------------------------
# Advanced SIMD
# ------------------------------------------------------------------------------------------------
def _neon(w, pc, rd, rn, rm):
    Q = (w >> 30) & 1
    U_ = (w >> 29) & 1
    size = (w >> 22) & 3
    nb = 16 if Q else 8

    if (w & 0x9F200400) == 0x0E200400:                      # three same
        op = (w >> 11) & 31
        if op == 3:                                         # logical / bit select
            if not U_:
                o = ("VAND", "VBIC", "VORR", "VORN")[size]
                return seq(f"rt_vbin_i<uint64_t,{o}>(c,{rd},{rn},{rm},{nb});", mn="v" + o[1:].lower())
            if size == 0:
                return seq(f"rt_vbin_i<uint64_t,VEOR>(c,{rd},{rn},{rm},{nb});", mn="veor")
            return seq(f"rt_vbitsel(c,{size - 1},{rd},{rn},{rm},{nb});", mn=("bsl", "bit", "bif")[size - 1])
        if op >= 24:                                        # floating point
            sz, s1 = size & 1, size >> 1
            if sz and not Q:
                return unimpl(w, pc, "v2d_in_64")
            F = FT[sz]
            tbl = {(0, 26, 0): "VFADD", (0, 26, 1): "VFSUB", (1, 27, 0): "VFMUL", (1, 31, 0): "VFDIV",
                   (0, 30, 0): "VFMAX", (0, 30, 1): "VFMIN", (0, 24, 0): "VFMAXNM", (0, 24, 1): "VFMINNM",
                   (0, 28, 0): "VFCMEQ", (1, 28, 0): "VFCMGE", (1, 28, 1): "VFCMGT", (1, 26, 1): "VFABD",
                   (0, 25, 0): "VFMLA", (0, 25, 1): "VFMLS"}
            o = tbl.get((U_, op, s1))
            if o is None:
                return unimpl(w, pc, "vfp3")
            return seq(f"rt_vbin_f<{F},{o}>(c,{rd},{rn},{rm},{nb});", mn="v" + o[1:].lower())
        if size == 3 and not Q:
            return unimpl(w, pc, "v1d")
        T = UT[size]
        tbl = {(0, 16): "VADD", (1, 16): "VSUB", (0, 19): "VMUL", (1, 17): "VCMEQ", (0, 17): "VCMTST",
               (0, 6): "VCMGT", (1, 6): "VCMHI", (0, 7): "VCMGE", (1, 7): "VCMHS",
               (0, 12): "VSMAX", (0, 13): "VSMIN", (1, 12): "VUMAX", (1, 13): "VUMIN"}
        o = tbl.get((U_, op))
        if o is None or (o == "VMUL" and size == 3) or (o in ("VSMAX", "VSMIN", "VUMAX", "VUMIN") and size == 3):
            return unimpl(w, pc, "v3same")
        return seq(f"rt_vbin_i<{T},{o}>(c,{rd},{rn},{rm},{nb});", mn="v" + o[1:].lower())

    if (w & 0x9F3E0C00) == 0x0E200800:                      # two-register misc
        op = (w >> 12) & 31
        sz, s1 = size & 1, size >> 1
        key = (U_, op)
        if key == (1, 5) and size == 0:
            return seq(f"rt_vun<uint8_t,VUNOT>(c,{rd},{rn},{nb});", mn="vnot")
        if key in ((0, 11), (1, 11)):
            if size == 3 and not Q:
                return unimpl(w, pc, "v1d")
            o = "VUABS" if U_ == 0 else "VUNEG"
            return seq(f"rt_vun<{UT[size]},{o}>(c,{rd},{rn},{nb});", mn="vabs" if U_ == 0 else "vneg")
        fp = {(0, 15, 1): "VUFABS", (1, 15, 1): "VUFNEG", (1, 31, 1): "VUFSQRT", (0, 29, 0): "VUSCVTF",
              (1, 29, 0): "VUUCVTF", (0, 27, 1): "VUFCVTZS", (1, 27, 1): "VUFCVTZU"}.get((U_, op, s1))
        if fp and (sz or Q):
            return seq(f"rt_vun<{UT[2 + sz]},{fp}>(c,{rd},{rn},{nb});", mn="v" + fp[2:].lower())
        return unimpl(w, pc, "v2misc")

    if (w & 0x9FE08400) == 0x0E000400:                      # copy group: DUP/INS/UMOV/SMOV
        imm5, imm4, op = (w >> 16) & 31, (w >> 11) & 15, (w >> 29) & 1
        if imm5 & 1:
            sz, idx = 0, imm5 >> 1
        elif imm5 & 2:
            sz, idx = 1, imm5 >> 2
        elif imm5 & 4:
            sz, idx = 2, imm5 >> 3
        elif imm5 & 8:
            sz, idx = 3, imm5 >> 4
        else:
            return unimpl(w, pc, "copy")
        T = UT[sz]
        if op == 0 and imm4 == 0:                           # DUP (element)
            return seq(f"rt_vdup<{T}>(c,{rd},rt_vget<{T}>(c,{rn},{idx}),{nb});", mn="dup")
        if op == 0 and imm4 == 1:                           # DUP (general)
            return seq(f"rt_vdup<{T}>(c,{rd},({T}){R(rn, True)},{nb});", mn="dup")
        if op == 0 and imm4 == 3 and Q:                     # INS (general)
            return seq(f"rt_vput<{T}>(c.vr[{rd}],{idx},({T}){R(rn, True)});", mn="ins")
        if op == 1 and Q:                                   # INS (element)
            return seq(f"rt_vput<{T}>(c.vr[{rd}],{idx},rt_vget<{T}>(c,{rn},{imm4 >> sz}));", mn="ins")
        if op == 0 and imm4 == 7 and ((sz < 3 and not Q) or (sz == 3 and Q)):   # UMOV
            return seq(W(rd, bool(Q), f"rt_vget<{T}>(c,{rn},{idx})"), mn="umov")
        if op == 0 and imm4 == 5 and sz < 3 and (sz < 2 or Q):                   # SMOV
            return seq(W(rd, bool(Q), f"(uint64_t)(int64_t)rt_vget<{ST[sz]}>(c,{rn},{idx})"), mn="smov")
        return unimpl(w, pc, "copy")

    if (w & 0x9FF80400) == 0x0F000400:                      # modified immediate
        cmode, op = (w >> 12) & 15, (w >> 29) & 1
        imm8 = ((w >> 16) & 7) << 5 | ((w >> 5) & 31)
        hi = cmode >> 1
        mode = 0
        if hi < 6:
            if cmode & 1:
                mode = 2 if op else 1                       # BIC / ORR
        if hi < 4:
            p = imm8 << (8 * hi); p |= p << 32
        elif hi < 6:
            p = imm8 << (8 * (hi - 4)); p |= p << 16; p |= p << 32
        elif hi == 6:
            p = ((imm8 << 8) | 0xFF) if cmode == 12 else ((imm8 << 16) | 0xFFFF); p |= p << 32
        else:
            if cmode == 14 and not op:
                p = imm8 * 0x0101010101010101
            elif cmode == 14:
                p = sum(0xFF << (8 * i) for i in range(8) if (imm8 >> i) & 1)
            elif not op:
                p = vfp_expand_imm(imm8, False); p |= p << 32
            elif Q:
                p = vfp_expand_imm(imm8, True)
            else:
                return unimpl(w, pc, "movi")
        if op and mode == 0 and hi < 7:                     # MVNI
            p = ~p & M64
        return seq(f"rt_vimm(c,{rd},0x{p & M64:x}ull,{nb},{mode});", mn=("movi", "orr_imm", "bic_imm")[mode])

    if (w & 0xBF208C00) == 0x0E000800:                      # ZIP / UZP / TRN
        opc = (w >> 12) & 7
        k = {1: "VUZP1", 2: "VTRN1", 3: "VZIP1", 5: "VUZP2", 6: "VTRN2", 7: "VZIP2"}.get(opc)
        if k is None or (size == 3 and not Q):
            return unimpl(w, pc, "perm")
        return seq(f"rt_vperm<{UT[size]},{k}>(c,{rd},{rn},{rm},{nb});", mn=k[1:].lower())
    if (w & 0xBFE08400) == 0x2E000000:                      # EXT
        imm = (w >> 11) & 15
        if not Q and imm >= 8:
            return unimpl(w, pc, "ext")
        return seq(f"rt_vext(c,{rd},{rn},{rm},{nb},{imm});", mn="ext")

    if (w & 0x9F800400) == 0x0F000400:                      # shift by immediate
        immh, immb, op = (w >> 19) & 15, (w >> 16) & 7, (w >> 11) & 31
        if immh == 0:
            return None
        sz = 3 if immh & 8 else 2 if immh & 4 else 1 if immh & 2 else 0
        esize = 8 << sz
        v = (immh << 3) | immb
        if op == 0:                                         # SSHR / USHR
            if sz == 3 and not Q:
                return unimpl(w, pc, "v1d")
            k = 1 if U_ else 2
            return seq(f"rt_vshift<{UT[sz]},{k}>(c,{rd},{rn},{2 * esize - v},{nb});", mn="ushr" if U_ else "sshr")
        if op == 10 and not U_:                             # SHL
            if sz == 3 and not Q:
                return unimpl(w, pc, "v1d")
            return seq(f"rt_vshift<{UT[sz]},0>(c,{rd},{rn},{v - esize},{nb});", mn="shl")
        if op == 20 and sz < 3:                             # SSHLL / USHLL (+2)
            return seq(f"rt_vshll<{UT[sz]},{UT[sz + 1]},{'false' if U_ else 'true'}>(c,{rd},{rn},{v - esize},{'true' if Q else 'false'});",
                       mn="ushll" if U_ else "sshll")
        return unimpl(w, pc, "vshift")

    if (w & 0x9F000400) == 0x0F000000:                      # vector x element (FP only)
        op, H, L_, M_ = (w >> 12) & 15, (w >> 11) & 1, (w >> 21) & 1, (w >> 20) & 1
        if (size & 2) and ((not U_ and op in (1, 5, 9))):
            sz = size & 1
            if sz and (L_ or not Q):
                return unimpl(w, pc, "velem")
            idx = H if sz else (H << 1) | L_
            F = FT[sz]
            o = {1: "VFMLA", 5: "VFMLS", 9: "VFMUL"}[op]
            return seq(f"rt_vbin_f<{F},{o}>(c,{rd},{rn},{rm},{nb},{idx});", mn="v" + o[1:].lower() + "_elem")
        return unimpl(w, pc, "velem")
    return None


def lift_fp(w, pc):
    rd, rn, rm = w & 31, (w >> 5) & 31, (w >> 16) & 31
    top = (w >> 24) & 0x7F
    if top in (0x1E, 0x1F):
        return _scalar_fp(w, pc, rd, rn, rm)
    r = _fp_ldst(w, pc, rd, rn, rm)
    if r is not None:
        return r
    if ((w >> 28) & 1) == 0 and ((w >> 24) & 0x1F) in (0x0E, 0x0F):
        return _neon(w, pc, rd, rn, rm)
    return None
