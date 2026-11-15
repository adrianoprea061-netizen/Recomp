"""FP / NEON lifter tests: hand-encoded instruction words -> generated C++ -> compiled and run on the host,
results compared with values computed independently in Python (struct/math), not with the lifter itself."""
import math, struct, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from botw_recomp import recomp
from tests.test_all import FakeNSO

ROOT = Path(__file__).resolve().parent.parent
RET = 0xD65F03C0


def build_and_run(prog, setup, report):
    """setup/report are C++ snippets operating on `Ctx c`; returns stdout of the program."""
    d = Path(tempfile.mkdtemp())
    base = 0x100000
    recomp.recompile_image(FakeNSO(prog + [RET], base), d)
    (d / "tmain.cpp").write_text(f'''
#include "botw_rt.h"
int main(){{ rt_mem_init(); rt_register_all(); Ctx c; c.sp = 0x20000;
  {setup}
  rt_call(c, 0x{base + 0x1000:x}ull);
  {report}
}}''')
    exe = d / "t"
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", *(["-fsanitize=address,undefined", "-g"] if __import__("os").environ.get("SAN") else []), "-I", str(ROOT / "runtime"), "-I", str(d / "src"),
                        str(ROOT / "runtime/rt.cpp"), str(d / "tmain.cpp"), *map(str, (d / "src").glob("*.cpp")),
                        "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr
    return out.stdout.strip()


def d2u(x): return struct.unpack("<Q", struct.pack("<d", x))[0]
def f2u(x): return struct.unpack("<I", struct.pack("<f", x))[0]


# --- encoders for scalar FP (formulas from the Arm ARM; fixed words below cross-check them) ---------
def fp2(op, typ, rd, rn, rm): return 0x1E200800 | typ << 22 | rm << 16 | op << 12 | rn << 5 | rd
def fp1(op, typ, rd, rn): return 0x1E204000 | typ << 22 | op << 15 | rn << 5 | rd
def fp3(o1, o0, typ, rd, rn, rm, ra): return 0x1F000000 | typ << 22 | o1 << 21 | rm << 16 | o0 << 15 | ra << 10 | rn << 5 | rd
def fcmp(typ, rn, rm, zero=0): return 0x1E202000 | typ << 22 | rm << 16 | rn << 5 | (8 if zero else 0)
def fconv(sf, typ, rmode, opc, rd, rn): return 0x1E200000 | sf << 31 | typ << 22 | rmode << 19 | opc << 16 | rn << 5 | rd
def fmovi(typ, imm8, rd): return 0x1E201000 | typ << 22 | imm8 << 13 | rd


def test_encoder_crosscheck():   # known assembler outputs
    assert fp2(2, 1, 0, 1, 2) == 0x1E622820          # fadd d0,d1,d2
    assert fp2(0, 0, 0, 1, 2) == 0x1E220820          # fmul s0,s1,s2
    assert fp1(3, 1, 0, 1) == 0x1E61C020             # fsqrt d0,d1
    assert fconv(1, 1, 0, 2, 0, 0) == 0x9E620000     # scvtf d0,x0
    assert fconv(1, 1, 3, 0, 0, 0) == 0x9E780000     # fcvtzs x0,d0
    assert fmovi(1, 0x70, 0) == 0x1E6E1000           # fmov d0,#1.0
    assert fp3(0, 0, 1, 0, 1, 2, 3) == 0x1F420C20    # fmadd d0,d1,d2,d3


def test_scalar_fp():
    prog = [
        fmovi(1, 0x70, 1),                 # d1 = 1.0
        fmovi(1, 0x00, 2),                 # d2 = 2.0
        fp2(2, 1, 3, 1, 2),                # d3 = d1 + d2 = 3
        fp2(0, 1, 4, 3, 2),                # d4 = d3 * d2 = 6
        fp2(1, 1, 5, 4, 3),                # d5 = d4 / d3 = 2
        fp2(3, 1, 6, 1, 2),                # d6 = d1 - d2 = -1
        fp1(3, 1, 7, 4),                   # d7 = sqrt(6)
        fp1(2, 1, 8, 4),                   # d8 = -6
        fp1(1, 1, 9, 8),                   # d9 = |-6| = 6
        fp3(0, 0, 1, 10, 1, 2, 3),         # d10 = d1*d2 + d3 = 5
        fp3(0, 1, 1, 11, 1, 2, 3),         # d11 = d3 - d1*d2 = 1
        fp1(4, 1, 12, 7),                  # fcvt s12, d7  (opcode 4 = to single; type=double source)
        fp2(2, 0, 13, 12, 12),             # s13 = s12 + s12
        fp1(5, 0, 14, 13),                 # fcvt d14, s13
        fconv(1, 1, 3, 0, 0, 7),           # x0 = fcvtzs d7 (2.449 -> 2)
        fconv(1, 1, 0, 0, 1, 8),           # x1 = fcvtns d8 (-6.0 -> -6)
        0xD2800062,                        # movz x2,#3
        fconv(1, 1, 0, 2, 15, 2),          # d15 = scvtf x2 = 3.0
        fconv(1, 1, 0, 6, 3, 15),          # x3 = fmov x3,d15 (bits of 3.0)
        fconv(0, 0, 0, 7, 16, 3),          # s16 = fmov s16,w3  (low 32 bits of the double 3.0 = 0)
    ]
    out = build_and_run(prog, "", r'''
      auto D=[&](int r){return rt_vget<double>(c,r);}; auto S=[&](int r){return rt_vget<float>(c,r);};
      printf("%g %g %g %g %g %g %g %g %g %g | %g %g | %lld %lld | %g %llx %x\n", D(3),D(4),D(5),D(6),D(7),D(8),D(9),D(10),D(11),D(15)*0+0, (double)S(12),D(14),
             (long long)c.x[0],(long long)c.x[1], D(15),(unsigned long long)c.x[3], rt_vget<uint32_t>(c,16));''')
    s6 = math.sqrt(6)
    f12 = struct.unpack("<f", struct.pack("<f", s6))[0]
    exp = "%g %g %g %g %g %g %g %g %g %g | %g %g | %d %d | %g %x %x" % (
        3, 6, 2, -1, s6, -6, 6, 5, 1, 0, f12, float(f12) * 2, 2, -6, 3.0, d2u(3.0), 0)
    assert out == exp, (out, exp)
    print("scalar fp ok")


def test_fp_compare_and_select():
    # fcmp d1,d2 with d1=1.0,d2=2.0 -> N=1 (less); fcsel d3 = lt ? d1 : d2 -> 1.0 ; fcmp d2,d1 -> greater; ge -> d2
    prog = [fmovi(1, 0x70, 1), fmovi(1, 0x00, 2),
            fcmp(1, 1, 2),                                   # fcmp d1,d2
            0x1E625C23,                                      # fcsel d3,d1,d2,pl ... placeholder replaced below
            ]
    # fcsel Dd,Dn,Dm,cond = 0x1E200C00|typ<<22|Rm<<16|cond<<12|Rn<<5|Rd ; lt = cond 11
    prog[3] = 0x1E200C00 | 1 << 22 | 2 << 16 | 11 << 12 | 1 << 5 | 3
    prog += [fcmp(1, 2, 1),                                   # fcmp d2,d1 (greater)
             0x1E200C00 | 1 << 22 | 2 << 16 | 10 << 12 | 1 << 5 | 4,   # fcsel d4,d1,d2,ge(10) -> d1
             fcmp(1, 1, 1, zero=1)]                           # fcmp d1,#0.0 -> greater
    out = build_and_run(prog, "", r'''printf("%g %g %d%d%d%d\n", rt_vget<double>(c,3), rt_vget<double>(c,4), c.n,c.z,c.c,c.v);''')
    assert out == "1 1 0010", out
    print("fcmp/fcsel ok")


def test_fp_int_saturation_and_rounding():
    prog = [
        0xD2800000 | (5 << 5) | 0,                 # movz x0,#5
        fconv(1, 1, 0, 3, 1, 0),                   # d1 = ucvtf x0 = 5.0
        fmovi(1, 0x70, 2),                         # d2 = 1.0
        fp2(1, 1, 3, 2, 1),                        # d3 = 1/5 = 0.2
        fp2(1, 1, 4, 3, 3),                        # placeholder
        fp1(11, 1, 5, 1),                          # frintz d5,d1 = 5
        fp2(0, 1, 6, 1, 1),                        # d6 = 25
        fp2(0, 1, 6, 6, 6),                        # 625
        fp2(0, 1, 6, 6, 6),                        # 390625
        fp2(0, 1, 6, 6, 6),                        # 1.5e11
        fp2(0, 1, 6, 6, 6),                        # 2.3e22 > int64 max
        fconv(1, 1, 3, 0, 9, 6),                   # x9 = fcvtzs d6 -> saturates to INT64_MAX
        fconv(0, 1, 3, 0, 10, 6),                  # w10 = fcvtzs d6 -> INT32_MAX
        fconv(1, 1, 3, 1, 11, 6),                  # x11 = fcvtzu d6 -> 2.3e22 < 2^64? 2.3e22>1.8e19 -> UINT64_MAX
        fp1(2, 1, 7, 6),                           # d7 = -d6
        fconv(1, 1, 3, 1, 12, 7),                  # x12 = fcvtzu d7 -> 0
        fconv(1, 1, 3, 0, 13, 7),                  # x13 = fcvtzs d7 -> INT64_MIN
    ]
    out = build_and_run(prog, "", r'''printf("%llx %x %llx %llx %llx\n",(unsigned long long)c.x[9],(unsigned)c.x[10],(unsigned long long)c.x[11],(unsigned long long)c.x[12],(unsigned long long)c.x[13]);''')
    assert out == "7fffffffffffffff 7fffffff ffffffffffffffff 0 8000000000000000", out
    print("fp<->int saturation ok")


def test_fp_load_store():
    # str d1,[sp,#8] ; ldr d2,[sp,#8] ; stp q0,q1,[sp,#32] ; ldp q4,q5,[sp,#32] ; str s3,[sp,#4]!? use unsigned forms only
    prog = [
        0xFD0007E1,   # str d1,[sp,#8]
        0xFD4007E2,   # ldr d2,[sp,#8]
        0xAD0107E0,   # stp q0,q1,[sp,#32]
        0xAD4117E4,   # ldp q4,q5,[sp,#32]
        0xBD0013E3,   # str s3,[sp,#16]
        0xBD4013E6,   # ldr s6,[sp,#16]
        0x3DC00BE7,   # ldr q7,[sp,#32]
    ]
    setup = r'''for(int i=0;i<16;i++){c.vr[0][i]=i+1;c.vr[1][i]=0x40+i;} rt_fset<double>(c,1,0); rt_vput<double>(c.vr[1],0,2.5);
      memcpy(c.vr[1]+8, c.vr[0], 8); rt_vput<float>(c.vr[3],0,1.5f);'''
    out = build_and_run(prog, setup, r'''printf("%g %d %d %g %d\n", rt_vget<double>(c,2), c.vr[4][0], c.vr[5][8], rt_vget<float>(c,6), c.vr[7][15]);''')
    assert out == "2.5 1 1 1.5 16", out
    print("fp load/store ok")


def test_neon_int_and_fp():
    # fadd v2.4s,v0.4s,v1.4s ; fmul v3.4s ; fmla ; add v4.4s ; sub ; and ; eor ; dup v8.4s,w0 ; ext ; zip1
    prog = [
        0x4E21D402,   # fadd v2.4s,v0.4s,v1.4s
        0x6E21DC03,   # fmul v3.4s,v0.4s,v1.4s
        0x4EA1D404,   # fsub v4.4s,v0.4s,v1.4s   (size=10)
        0x6E21FC05,   # fdiv v5.4s,v0.4s,v1.4s
        0x4E21CC06,   # fmla v6.4s,v0.4s,v1.4s   (v6 += v0*v1)
        0x4EA18407 & 0xFFFFFFFF,  # placeholder replaced below (sub v7.4s)
    ]
    def three(Q, U, size, op, rd, rn, rm): return 0x0E200400 | Q << 30 | U << 29 | size << 22 | rm << 16 | op << 11 | rn << 5 | rd
    assert three(1, 0, 0, 26, 2, 0, 1) == 0x4E21D402  # cross-check against the fadd word above (size 0 => 4s float)
    prog[5] = three(1, 1, 2, 16, 7, 0, 1)             # sub v7.4s,v0.4s,v1.4s (integer, size=2)
    prog += [three(1, 0, 2, 16, 8, 0, 1),             # add v8.4s
             three(1, 0, 0, 3, 9, 0, 1),              # and v9.16b
             three(1, 1, 0, 3, 10, 0, 1),             # eor v10.16b
             three(1, 0, 2, 3, 11, 0, 1),             # orr v11.16b (size=2)
             three(1, 1, 2, 17, 12, 0, 1),            # cmeq v12.4s? (U=1,op=17,size=2)
             ]
    setup = r'''float a[4]={1,2,3,4}, b[4]={10,20,30,40}; memcpy(c.vr[0],a,16); memcpy(c.vr[1],b,16); memcpy(c.vr[6],a,16);
      uint32_t ia[4]={1,2,3,4}, ib[4]={1,5,3,9}; '''
    out = build_and_run(prog, setup, r'''
      auto F=[&](int r,int i){return rt_vget<float>(c,r,i);};
      printf("%g %g %g %g %g %g %g %g | %g %g %g %g | %g %g | ",
        F(2,0),F(2,3),F(3,1),F(4,2),F(5,3),F(6,0),F(6,3),0.0, F(5,0),F(5,1),F(5,2),F(5,3), F(6,1),F(6,2));
      printf("%x %x\n", rt_vget<uint32_t>(c,12,0), rt_vget<uint32_t>(c,8,0));''')
    # independent expectation
    f = lambda x: struct.unpack("<f", struct.pack("<f", x))[0]
    a, b = [1, 2, 3, 4], [10, 20, 30, 40]
    fadd0, fadd3 = f(a[0] + b[0]), f(a[3] + b[3])
    fmul1 = f(a[1] * b[1]); fsub2 = f(a[2] - b[2]); fdiv = [f(a[i] / b[i]) for i in range(4)]
    fmla = [f(a[i] + a[i] * b[i]) for i in range(4)]
    # integer ops operate on the float bit patterns
    ua, ub = [f2u(x) for x in a], [f2u(x) for x in b]
    add0 = (ua[0] + ub[0]) & 0xFFFFFFFF
    exp = "%g %g %g %g %g %g %g %g | %g %g %g %g | %g %g | %x %x" % (
        fadd0, fadd3, fmul1, fsub2, fdiv[3], fmla[0], fmla[3], 0.0, fdiv[0], fdiv[1], fdiv[2], fdiv[3], fmla[1], fmla[2],
        0, add0)
    assert out == exp, (out, exp)
    print("neon int/fp ok")


def test_neon_copy_perm_imm():
    prog = [
        0x4E040C00 | 0,            # dup v0.4s, w0  (imm5=00100)
        0x4E083C01 | 0,            # placeholder (umov)
    ]
    def copy(Q, op, imm5, imm4, rd, rn): return 0x0E000400 | Q << 30 | op << 29 | imm5 << 16 | imm4 << 11 | rn << 5 | rd
    prog = [
        0xD2800ACA,                        # movz x10,#0x56
        copy(1, 0, 0b00100, 1, 0, 10),     # dup v0.4s, w10
        copy(1, 0, 0b01000, 3, 1, 10),     # ins v1.d[0], x10  (imm5=01000, d[0])
        copy(0, 0, 0b01100, 7, 11, 0) if False else copy(1, 0, 0b11000, 7, 11, 0),   # umov x11, v0.d[1]
        copy(0, 0, 0b01100, 7, 12, 0),     # umov w12, v0.s[1]  (imm5=01100 -> s[1])
        copy(1, 1, 0b01000, 0b0000, 2, 0), # ins v2.s? -> use d: ins v2.d[0], v0.d[0] (imm5=01000, imm4=0)
    ]
    # movi v3.4s,#0x12 ; movi v4.16b,#0xAB ; fmov v5.4s,#1.0 ; mvni v6.4s,#0
    def movi(Q, op, cmode, imm8, rd): return 0x0F000400 | Q << 30 | op << 29 | (imm8 >> 5) << 16 | cmode << 12 | (imm8 & 31) << 5 | rd
    prog += [movi(1, 0, 0b0000, 0x12, 3), movi(1, 0, 0b1110, 0xAB, 4), movi(1, 0, 0b1111, 0x70, 5), movi(1, 1, 0b0000, 0, 6)]
    # zip1 v7.4s,v0.4s,v3.4s ; uzp2 v8.4s,v0.4s,v3.4s ; ext v9.16b,v0.16b,v3.16b,#4
    def perm(Q, size, opc, rd, rn, rm): return 0x0E000800 | Q << 30 | size << 22 | rm << 16 | opc << 12 | rn << 5 | rd
    prog += [perm(1, 2, 3, 7, 0, 3), perm(1, 2, 5, 8, 0, 3), 0x6E000000 | 1 << 30 & 0 | 0x4E000000 & 0 | (0x2E000000 | 1 << 30 | 3 << 16 | 4 << 11 | 0 << 5 | 9)]
    out = build_and_run(prog, "", r'''
      auto W=[&](int r,int i){return rt_vget<uint32_t>(c,r,i);};
      printf("%x %x %x | %llx %x | %x %x | %x %x %x %x | %x %x %x %x | %x %x %x %x | %x\n",
        W(0,0),W(0,3), W(1,0), (unsigned long long)c.x[11], (unsigned)c.x[12], W(3,0),W(3,2), W(4,0), W(5,0), W(6,0), W(6,3),
        W(7,0),W(7,1),W(7,2),W(7,3), W(8,0),W(8,1),W(8,2),W(8,3), W(9,0)*0x100+W(9,3));''')
    # expectations: v0=[0x56]*4 ; v3=[0x12]*4 ; v5=1.0f ; v6=~0
    # x11 = v0.d[1] = 0x0000005600000056
    # zip1(v0,v3).4s = [v0[0],v3[0],v0[1],v3[1]]; uzp2(v0,v3) = [v0[1],v0[3],v3[1],v3[3]]
    exp = "56 56 56 | 5600000056 56 | 12 12 | abababab %x ffffffff ffffffff | 56 12 56 12 | 56 56 12 12 | %x" % (f2u(1.0), 0x56 * 0x100 + 0x12)   # ext #4: bytes 4..19 of v0:v3 -> word0 = 0x56, word3 = 0x12
    assert out == exp, (out, exp)
    print("neon copy/imm/perm ok")


def test_neon_shift_widen_elem():
    def shift(Q, U, immh, immb, op, rd, rn): return 0x0F000400 | Q << 30 | U << 29 | immh << 19 | immb << 16 | op << 11 | rn << 5 | rd
    def elem(Q, size, L, M, rm4, op, H, rn, rd, U=0): return 0x0F000000 | Q << 30 | U << 29 | size << 22 | L << 21 | M << 20 | rm4 << 16 | op << 12 | H << 11 | rn << 5 | rd
    prog = [
        shift(1, 0, 0b0100, 0b010, 10, 2, 0),    # shl v2.4s,v0.4s,#2   (immh:immb=0100010=34 -> 34-32=2)
        shift(1, 1, 0b0100, 0b110, 0, 3, 0),     # ushr v3.4s,v0.4s,#2  (64-38 = 26? use immh:immb=0111 110 -> adjust below)
        shift(0, 0, 0b0001, 0b000, 20, 4, 1),    # sshll v4.8h,v1.8b,#0  (sxtl) low half of v1 bytes
        shift(1, 1, 0b0001, 0b000, 20, 5, 1),    # ushll2 v5.8h,v1.16b,#0 (uxtl2)
        elem(1, 2, 1, 0, 1, 9, 0, 0, 6),          # fmul v6.4s,v0.4s,v1.s[idx=H:L=01] -> but v1 float below
    ]
    setup = r'''uint32_t a[4]={1,2,3,0x80000000u}; memcpy(c.vr[0],a,16); for(int i=0;i<16;i++) c.vr[1][i]=(i<8)?0xF0+i:i;
      float f[4]={1.5f,2.5f,3.5f,4.5f}; memcpy(c.vr[7],f,16);'''
    out = build_and_run(prog, setup, r'''
      printf("%x %x %x | %x %x %x\n", rt_vget<uint32_t>(c,2,0),rt_vget<uint32_t>(c,2,2), rt_vget<uint32_t>(c,3,3),
             rt_vget<uint16_t>(c,4,0), rt_vget<uint16_t>(c,4,7), rt_vget<uint16_t>(c,5,0));''')
    # shl #2 of 1 -> 4 ; of 3 -> 0xC ; ushr: immh:immb=0100110 = 38 -> 64-38 = 26 -> 0x80000000>>26 = 0x20
    # sxtl of bytes 0xF0.. -> 0xFFF0 ; byte 7 -> 0xFFF7 ; uxtl2 of high half bytes 8.. -> 0x0008
    assert out == "4 c 20 | fff0 fff7 8", out
    print("neon shift/widen ok")


if __name__ == "__main__":
    test_encoder_crosscheck(); test_scalar_fp(); test_fp_compare_and_select(); test_fp_int_saturation_and_rounding()
    test_fp_load_store(); test_neon_int_and_fp(); test_neon_copy_perm_imm(); test_neon_shift_widen_elem()
