"""AArch64 (integer subset) -> C++ lifter. Dependency-free decoder.
Unhandled encodings (NEON/FP, LSE atomics, ...) become RT_UNIMPL traps and are
counted so you can see exactly what is left to implement."""
M64 = (1 << 64) - 1


def sx(v, bits):
    return v - (1 << bits) if (v >> (bits - 1)) & 1 else v


def U(v, sf):
    return f"0x{v & (M64 if sf else 0xFFFFFFFF):x}{'ull' if sf else 'u'}"


def R(n, sf, sp=False):
    if n == 31:
        if sp:
            return "c.sp" if sf else "(uint32_t)c.sp"
        return "0ull" if sf else "0u"
    return f"c.x[{n}]" if sf else f"(uint32_t)c.x[{n}]"


def W(n, sf, expr, sp=False):
    if n == 31 and not sp:
        return f"(void)({expr});"
    t = "c.sp" if n == 31 else f"c.x[{n}]"
    return f"{t} = {expr};" if sf else f"{t} = (uint32_t)({expr});"


class L:
    __slots__ = ("kind", "lines", "cond", "target", "reg", "mn")

    def __init__(self, kind="seq", lines=(), cond=None, target=None, reg=None, mn=""):
        self.kind, self.lines, self.cond, self.target, self.reg, self.mn = kind, list(lines), cond, target, reg, mn


def blk(*s):
    return "{ " + " ".join(x for x in s if x) + " }"


def seq(*lines, mn=""):
    return L("seq", [blk(*lines)] if lines else [], mn=mn)


def unimpl(w, pc, mn="unimpl"):
    return L("unimpl", [f"RT_UNIMPL(c, 0x{pc:x}ull, 0x{w:08x}u);"], mn=mn)


def shifted(v, sf, typ, amt):
    if amt == 0:
        return v
    if typ == 0:
        return f"({v} << {amt})"
    if typ == 1:
        return f"({v} >> {amt})"
    if typ == 2:
        return (f"((uint64_t)((int64_t){v} >> {amt}))" if sf else f"((uint32_t)((int32_t){v} >> {amt}))")
    return f"rt_ror{64 if sf else 32}({v}, {amt})"


def extend(rm, opt, sh):
    v = R(rm, True)
    e = ["(uint64_t)(uint8_t)%s", "(uint64_t)(uint16_t)%s", "(uint64_t)(uint32_t)%s", "%s",
         "(uint64_t)(int64_t)(int8_t)%s", "(uint64_t)(int64_t)(int16_t)%s",
         "(uint64_t)(int64_t)(int32_t)%s", "%s"][opt] % v
    return f"({e} << {sh})" if sh else f"({e})"


def mask(w):
    return (1 << w) - 1


def bitmask_imm(n, imms, immr, ds):
    comb = (n << 6) | (~imms & 0x3F)
    if comb == 0:
        return None
    length = comb.bit_length() - 1
    if length < 1:
        return None
    esize = 1 << length
    if esize > ds:
        return None
    lv = esize - 1
    S, Rr = imms & lv, immr & lv
    if S == lv:
        return None
    welem = (1 << (S + 1)) - 1
    elem = (((welem >> Rr) | (welem << (esize - Rr))) & mask(esize)) if Rr else welem
    res = 0
    for i in range(0, ds, esize):
        res |= elem << i
    return res


def adds(sf, a, b, sub, S, rd, sp_dest=False):
    if S:
        if sf:
            e = f"rt_adds64(c, {a}, {'~' if sub else ''}({b}), {1 if sub else 0})"
        else:
            e = f"rt_adds32(c, {a}, {'~' if sub else ''}({b}), {1 if sub else 0})"
        return W(rd, sf, e)
    return W(rd, sf, f"{a} {'-' if sub else '+'} {b}", sp=sp_dest)


def lift(w, pc):
    sf = w >> 31
    rd, rn, rm = w & 31, (w >> 5) & 31, (w >> 16) & 31

    r = lift_fp(w, pc)          # scalar FP, SIMD&FP loads/stores, Advanced SIMD subset
    if r is not None:
        return r

    # ---- system / hints / barriers ----
    if (w & 0xFFFFF01F) == 0xD503201F:
        return seq(mn="hint")
    if (w & 0xFFFFF0FF) in (0xD50330BF, 0xD503309F, 0xD50330DF):
        return seq("__atomic_thread_fence(__ATOMIC_SEQ_CST);", mn="barrier")
    if w == 0xD503305F:
        return seq("c.ex_addr = ~0ull;", mn="clrex")
    if (w & 0xFFE0001F) == 0xD4000001:
        return seq(f"rt_svc(c, {(w >> 5) & 0xFFFF});", mn="svc")
    if (w & 0xFFE0001F) == 0xD4200000:
        return unimpl(w, pc, "brk")
    if (w & 0xFFFFFFE0) == 0xD53BD040:
        return seq(W(rd, True, "c.tpidr_el0"), mn="mrs")
    if (w & 0xFFFFFFE0) == 0xD53BD060:
        return seq(W(rd, True, "c.tpidrro_el0"), mn="mrs")
    if (w & 0xFFFFFFE0) == 0xD53BE040:
        return seq(W(rd, True, "rt_cntvct()"), mn="mrs")
    if (w & 0xFFFFFFE0) == 0xD53BE000:
        return seq(W(rd, True, "rt_cntfrq()"), mn="mrs")
    if (w & 0xFFFFFFE0) == 0xD53B00E0:
        return seq(W(rd, True, "4ull"), mn="mrs")
    if (w & 0xFFFFFFE0) == 0xD50B7420:
        return seq(f"memset(g_mem + ({R(rd, True)} & ~63ull), 0, 64);", mn="dczva")

    # ---- branches ----
    if (w >> 26) & 0x1F == 5:
        t = (pc + sx(w & 0x3FFFFFF, 26) * 4) & M64
        return L("bl" if sf else "b", target=t, mn="bl" if sf else "b")
    if (w >> 24) == 0x54 and not (w >> 4) & 1:
        return L("cb", cond=f"rt_cond(c, {w & 15})", target=(pc + sx((w >> 5) & 0x7FFFF, 19) * 4) & M64, mn="b.cond")
    if (w >> 25) & 0x3F == 0x1A:
        z = R(rd, sf)
        cond = f"({z}) {'!=' if (w >> 24) & 1 else '=='} 0"
        return L("cb", cond=cond, target=(pc + sx((w >> 5) & 0x7FFFF, 19) * 4) & M64, mn="cbz")
    if (w >> 25) & 0x3F == 0x1B:
        bit = (sf << 5) | ((w >> 19) & 0x1F)
        z = R(rd, True)
        cond = f"((({z}) >> {bit}) & 1) {'!=' if (w >> 24) & 1 else '=='} 0"
        return L("cb", cond=cond, target=(pc + sx((w >> 5) & 0x3FFF, 14) * 4) & M64, mn="tbz")
    if (w & 0xFFFFFC1F) == 0xD61F0000:
        return L("br", reg=rn, mn="br")
    if (w & 0xFFFFFC1F) == 0xD63F0000:
        return seq(f"uint64_t t = {R(rn, True)};", f"c.x[30] = 0x{pc + 4:x}ull;", "rt_call(c, t);", mn="blr")
    if (w & 0xFFFFFC1F) == 0xD65F0000:
        return L("ret", mn="ret")

    # ---- data processing (immediate) ----
    if (w >> 23) & 0x3F == 0x22:      # add/sub imm
        imm = ((w >> 10) & 0xFFF) << (12 if (w >> 22) & 1 else 0)
        S, sub = (w >> 29) & 1, (w >> 30) & 1
        return seq(adds(sf, R(rn, sf, True), U(imm, sf), sub, S, rd, sp_dest=not S), mn="addsub")
    if (w >> 23) & 0x3F == 0x24:      # logical imm
        m = bitmask_imm((w >> 22) & 1, (w >> 10) & 0x3F, (w >> 16) & 0x3F, 64 if sf else 32)
        if m is None:
            return unimpl(w, pc, "badimm")
        opc = (w >> 29) & 3
        a = R(rn, sf)
        op = ("&", "|", "^", "&")[opc]
        e = f"{a} {op} {U(m, sf)}"
        if opc == 3:
            return seq(f"{'uint64_t' if sf else 'uint32_t'} r = {e};", f"rt_logic_flags{64 if sf else 32}(c, r);", W(rd, sf, "r"), mn="ands")
        return seq(W(rd, sf, e, sp=True), mn="logic")
    if (w >> 23) & 0x3F == 0x25:      # move wide
        opc, hw, imm = (w >> 29) & 3, (w >> 21) & 3, (w >> 5) & 0xFFFF
        s = hw * 16
        if opc == 0:
            return seq(W(rd, sf, U(~(imm << s), sf)), mn="movn")
        if opc == 2:
            return seq(W(rd, sf, U(imm << s, sf)), mn="movz")
        if opc == 3:
            return seq(W(rd, sf, f"({R(rd, sf)} & {U(~(0xFFFF << s), sf)}) | {U(imm << s, sf)}"), mn="movk")
        return unimpl(w, pc)
    if (w >> 24) & 0x1F == 0x10:      # adr/adrp
        imm = sx(((w >> 5) & 0x7FFFF) << 2 | ((w >> 29) & 3), 21)
        v = ((pc & ~0xFFF) + (imm << 12)) if sf else (pc + imm)
        return seq(W(rd, True, U(v, True)), mn="adr")
    if (w >> 23) & 0x3F == 0x26:      # bitfield
        opc, immr, imms = (w >> 29) & 3, (w >> 16) & 0x3F, (w >> 10) & 0x3F
        ds = 64 if sf else 32
        if opc == 3 or (not sf and (immr >= 32 or imms >= 32)):
            return unimpl(w, pc)
        src = R(rn, sf)
        if opc == 1:  # BFM
            if imms >= immr:
                wd, pos, sh = imms - immr + 1, immr, 0
                fld, put = f"(({src} >> {immr}) & {U(mask(wd), sf)})", 0
            else:
                wd = imms + 1
                fld, put = f"({src} & {U(mask(wd), sf)})", ds - immr
            m = mask(wd) << put
            return seq(W(rd, sf, f"({R(rd, sf)} & {U(~m, sf)}) | ({fld} << {put})"), mn="bfm")
        if imms >= immr:
            wd = imms - immr + 1
            f = f"(((uint64_t){src} >> {immr}) & {U(mask(wd), True)})"
            if opc == 0:
                e = f"(uint64_t)(((int64_t)({f} << {64 - wd})) >> {64 - wd})"
            else:
                e = f
        else:
            wd = imms + 1
            f = f"((uint64_t){src} & {U(mask(wd), True)})"
            if opc == 0:
                f = f"(uint64_t)(((int64_t)({f} << {64 - wd})) >> {64 - wd})"
            e = f"({f} << {ds - immr})"
        return seq(W(rd, sf, e), mn="sbfm" if opc == 0 else "ubfm")
    if (w >> 23) & 0x3F == 0x27 and not (w >> 21) & 1:   # extr
        imms = (w >> 10) & 0x3F
        a, b = R(rn, sf), R(rm, sf)
        if imms == 0:
            return seq(W(rd, sf, b), mn="extr")
        ds = 64 if sf else 32
        return seq(W(rd, sf, f"({b} >> {imms}) | ({a} << {ds - imms})"), mn="extr")

    # ---- data processing (register) ----
    if (w >> 24) & 0x1F == 0x0B:      # add/sub shifted / extended
        S, sub = (w >> 29) & 1, (w >> 30) & 1
        if (w >> 21) & 1:
            opt, sh = (w >> 13) & 7, (w >> 10) & 7
            b = extend(rm, opt, sh)
            if not sf:
                b = f"(uint32_t)({b})"
            return seq(adds(sf, R(rn, sf, True), b, sub, S, rd, sp_dest=not S), mn="addsub_ext")
        typ, amt = (w >> 22) & 3, (w >> 10) & 0x3F
        if typ == 3 or (not sf and amt >= 32):
            return unimpl(w, pc)
        return seq(adds(sf, R(rn, sf), shifted(R(rm, sf), sf, typ, amt), sub, S, rd), mn="addsub_reg")
    if (w >> 24) & 0x1F == 0x0A:      # logical shifted
        opc, typ, N, amt = (w >> 29) & 3, (w >> 22) & 3, (w >> 21) & 1, (w >> 10) & 0x3F
        if not sf and amt >= 32:
            return unimpl(w, pc)
        b = shifted(R(rm, sf), sf, typ, amt)
        if N:
            b = f"~({b})"
        a = R(rn, sf)
        if opc == 1 and rn == 31 and not N and typ == 0 and amt == 0:
            return seq(W(rd, sf, R(rm, sf)), mn="mov")
        op = ("&", "|", "^", "&")[opc]
        if opc == 3:
            return seq(f"{'uint64_t' if sf else 'uint32_t'} r = {a} & {b};", f"rt_logic_flags{64 if sf else 32}(c, r);", W(rd, sf, "r"), mn="ands")
        return seq(W(rd, sf, f"{a} {op} {b}"), mn="logic_reg")
    if (w & 0x1FE0FC00) == 0x1A000000:  # adc/sbc
        S, sub = (w >> 29) & 1, (w >> 30) & 1
        a, b = R(rn, sf), R(rm, sf)
        if S:
            f = "rt_adds64" if sf else "rt_adds32"
            return seq(W(rd, sf, f"{f}(c, {a}, {'~' if sub else ''}({b}), c.c)"), mn="adcs")
        return seq(W(rd, sf, f"{a} + {'~' if sub else ''}({b}) + (uint64_t)c.c"), mn="adc")
    if (w & 0x3FE00410) == 0x3A400000:  # ccmp/ccmn
        sub, imm = (w >> 30) & 1, (w >> 11) & 1
        cond, nzcv = (w >> 12) & 15, w & 15
        b = U(rm, sf) if imm else R(rm, sf)
        f = "rt_adds64" if sf else "rt_adds32"
        fl = f"c.n = {(nzcv >> 3) & 1}; c.z = {(nzcv >> 2) & 1}; c.c = {(nzcv >> 1) & 1}; c.v = {nzcv & 1};"
        return seq(f"if (rt_cond(c, {cond})) {{ (void){f}(c, {R(rn, sf)}, {'~' if sub else ''}({b}), {sub}); }} else {{ {fl} }}", mn="ccmp")
    if (w & 0x3FE00000) == 0x1A800000 and not (w >> 11) & 1:   # csel family
        op, o2, cond = (w >> 30) & 1, (w >> 10) & 1, (w >> 12) & 15
        b = R(rm, sf)
        alt = [b, f"{b} + 1", f"~({b})", f"(0 - {b})"][op * 2 + o2]
        return seq(W(rd, sf, f"rt_cond(c, {cond}) ? {R(rn, sf)} : ({alt})"), mn="csel")
    if (w & 0x7FE00000) == 0x1AC00000:  # 2-source
        opc = (w >> 10) & 0x3F
        a, b = R(rn, sf), R(rm, sf)
        n = 64 if sf else 32
        e = {2: f"rt_udiv{n}({a}, {b})", 3: f"rt_sdiv{n}({a}, {b})",
             8: f"{a} << ({b} & {n - 1})", 9: f"{a} >> ({b} & {n - 1})",
             10: (f"(uint64_t)((int64_t){a} >> ({b} & 63))" if sf else f"(uint32_t)((int32_t){a} >> ({b} & 31))"),
             11: f"rt_ror{n}({a}, ({b} & {n - 1}))"}.get(opc)
        return seq(W(rd, sf, e), mn="dp2") if e else unimpl(w, pc)
    if (w >> 24) & 0x1F == 0x1B:      # 3-source
        op31, o0, ra = (w >> 21) & 7, (w >> 15) & 1, (w >> 10) & 0x1F
        a, b = R(rn, sf), R(rm, sf)
        acc = R(ra, sf)
        sgn = "-" if o0 else "+"
        if op31 == 0:
            return seq(W(rd, sf, f"{acc} {sgn} {a} * {b}"), mn="madd")
        if op31 == 1:
            return seq(W(rd, True, f"{R(ra, True)} {sgn} (uint64_t)((int64_t)(int32_t){R(rn, False)} * (int64_t)(int32_t){R(rm, False)})"), mn="smaddl")
        if op31 == 5:
            return seq(W(rd, True, f"{R(ra, True)} {sgn} (uint64_t)((uint64_t)(uint32_t){R(rn, False)} * (uint64_t)(uint32_t){R(rm, False)})"), mn="umaddl")
        if op31 == 2 and not o0:
            return seq(W(rd, True, f"(uint64_t)(((__int128)(int64_t){R(rn, True)} * (int64_t){R(rm, True)}) >> 64)"), mn="smulh")
        if op31 == 6 and not o0:
            return seq(W(rd, True, f"(uint64_t)(((unsigned __int128){R(rn, True)} * {R(rm, True)}) >> 64)"), mn="umulh")
        return unimpl(w, pc)

    # ---- loads / stores (integer) ----
    g = (w >> 24) & 0x3F
    if g == 0x08:                     # exclusive / acquire-release
        size, Lb, o2, o1 = w >> 30, (w >> 22) & 1, (w >> 23) & 1, (w >> 21) & 1
        if o1:
            return unimpl(w, pc, "casp/cas")
        T = ["uint8_t", "uint16_t", "uint32_t", "uint64_t"][size]
        base = "c.sp" if rn == 31 else f"c.x[{rn}]"
        rs = (w >> 16) & 31
        if Lb:
            if o2:
                return seq(f"uint64_t a = {base};", W(rd, True, f"__atomic_load_n(({T}*)(g_mem + a), __ATOMIC_SEQ_CST)"), mn="ldar")
            return seq(f"uint64_t a = {base};", f"c.ex_addr = a; c.ex_val = rt_ld<{T}>(a);", W(rd, True, "c.ex_val"), mn="ldxr")
        if o2:
            return seq(f"uint64_t a = {base};", f"__atomic_store_n(({T}*)(g_mem + a), ({T}){R(rd, True)}, __ATOMIC_SEQ_CST);", mn="stlr")
        return seq(f"uint64_t a = {base}; {T} exp = ({T})c.ex_val;",
                   f"bool ok = c.ex_addr == a && __atomic_compare_exchange_n(({T}*)(g_mem + a), &exp, ({T}){R(rd, True)}, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);",
                   W(rs, False, "ok ? 0u : 1u"), "c.ex_addr = ~0ull;", mn="stxr")
    if g == 0x18:                     # ldr literal
        if (w >> 26) & 1:
            return unimpl(w, pc, "ldr_lit_simd")
        opc = w >> 30
        a = (pc + sx((w >> 5) & 0x7FFFF, 19) * 4) & M64
        ex = {0: f"rt_ld<uint32_t>({a:#x}ull)", 1: f"rt_ld<uint64_t>({a:#x}ull)",
              2: f"(uint64_t)(int64_t)rt_ld<int32_t>({a:#x}ull)"}.get(opc)
        return seq(W(rd, True, ex), mn="ldr_lit") if ex else seq(mn="prfm")
    if (w >> 27) & 7 == 5 and not (w >> 26) & 1:   # load/store pair (integer)
        opc, Lb, ptype = w >> 30, (w >> 22) & 1, (w >> 23) & 7
        if opc == 3:
            return unimpl(w, pc)
        scale = 2 if opc < 2 else 3
        off = sx((w >> 15) & 0x7F, 7) << scale
        rt2 = (w >> 10) & 31
        base = "c.sp" if rn == 31 else f"c.x[{rn}]"
        T = "uint32_t" if opc == 0 else "uint64_t"
        sz = 1 << scale
        if Lb:
            if opc == 1:
                acc = [W(rd, True, "(uint64_t)(int64_t)rt_ld<int32_t>(a)"), W(rt2, True, "(uint64_t)(int64_t)rt_ld<int32_t>(a + 4)")]
            else:
                acc = [W(rd, True, f"rt_ld<{T}>(a)"), W(rt2, True, f"rt_ld<{T}>(a + {sz})")]
        else:
            acc = [f"rt_st<{T}>(a, ({T}){R(rd, True)});", f"rt_st<{T}>(a + {sz}, ({T}){R(rt2, True)});"]
        o = U(off & M64, True)
        if ptype == 1:
            return seq("uint64_t a = %s;" % base, *acc, f"{base} = a + {o};", mn="ldp_post")
        if ptype == 3:
            return seq(f"uint64_t a = {base} + {o};", f"{base} = a;", *acc, mn="ldp_pre")
        return seq(f"uint64_t a = {base} + {o};", *acc, mn="ldp")
    if g in (0x38, 0x39) and not (w >> 26) & 1:   # single load/store
        size, opc = w >> 30, (w >> 22) & 3
        T = ["uint8_t", "uint16_t", "uint32_t", "uint64_t"][size]
        S_ = ["int8_t", "int16_t", "int32_t", "int64_t"][size]
        base = "c.sp" if rn == 31 else f"c.x[{rn}]"
        if opc == 0:
            acc = f"rt_st<{T}>(a, ({T}){R(rd, True)});"
        elif opc == 1:
            acc = W(rd, True, f"rt_ld<{T}>(a)")
        elif opc == 2 and size < 3:
            acc = W(rd, True, f"(uint64_t)(int64_t)rt_ld<{S_}>(a)")
        elif opc == 3 and size < 2:
            acc = W(rd, False, f"(uint32_t)(int32_t)rt_ld<{S_}>(a)")
        elif opc == 2 and size == 3:
            return seq(mn="prfm")
        else:
            return unimpl(w, pc)
        if g == 0x39:
            off = ((w >> 10) & 0xFFF) << size
            return seq(f"uint64_t a = {base} + {off}ull;", acc, mn="ldst")
        if not (w >> 21) & 1:
            simm, m = sx((w >> 12) & 0x1FF, 9), (w >> 10) & 3
            o = U(simm & M64, True)
            if m == 1:
                return seq(f"uint64_t a = {base};", acc, f"{base} = a + {o};", mn="ldst_post")
            if m == 3:
                return seq(f"uint64_t a = {base} + {o};", f"{base} = a;", acc, mn="ldst_pre")
            return seq(f"uint64_t a = {base} + {o};", acc, mn="ldur")
        if (w >> 10) & 3 == 2:
            opt, s = (w >> 13) & 7, (w >> 12) & 1
            if opt not in (2, 3, 6, 7):
                return unimpl(w, pc)
            ext = extend(rm, {2: 2, 3: 3, 6: 6, 7: 7}[opt], size if s else 0)
            return seq(f"uint64_t a = {base} + {ext};", acc, mn="ldst_reg")
    return unimpl(w, pc)


from .a64fp import lift_fp  # noqa: E402  (circular on purpose; needs the helpers above)
