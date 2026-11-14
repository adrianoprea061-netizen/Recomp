"""Self-contained tests: container crypto glue, LZ4, and the lifter (compile + run generated C++)."""
import os, struct, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from botw_recomp import container, nso as nsomod, recomp

ROOT = Path(__file__).resolve().parent.parent


def test_xts_ctr():
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    key = bytes(range(32)); data = bytes((i * 7) & 255 for i in range(0xC00))
    enc = b""
    for s in range(6):   # Nintendo XTS: big-endian sector number as tweak
        e = Cipher(algorithms.AES(key), modes.XTS(s.to_bytes(16, "big"))).encryptor()
        enc += e.update(data[s * 0x200:(s + 1) * 0x200])
    assert container.xts_decrypt(key, enc) == data
    k = bytes(range(16)); ctr8 = bytes([1, 2, 3, 4, 5, 6, 7, 8]); pt = bytes(range(256)) * 4
    iv = ctr8[::-1] + (0x1230 >> 4).to_bytes(8, "big")
    ct = Cipher(algorithms.AES(k), modes.CTR(iv)).encryptor().update(pt)
    assert container.ctr_decrypt(k, ctr8, 0x1230, ct) == pt
    print("xts/ctr ok")


def test_lz4():
    lits = b"abcdefgh"
    # token: 8 literals, match len 4+? ; offset 8, matchlen nibble 2 -> 6 bytes
    blk = bytes([(8 << 4) | 2]) + lits + struct.pack("<H", 8)
    blk += bytes([0x30]) + b"xyz"   # trailing 3 literals
    out = nsomod.lz4_block(blk, 8 + 6 + 3)
    assert out == b"abcdefgh" + b"abcdef" + b"xyz", out
    blk = bytes([(1 << 4) | 0]) + b"a" + struct.pack("<H", 1) + bytes([0x00])  # overlapping run
    assert nsomod.lz4_block(blk, 1 + 4) == b"aaaaa"
    print("lz4 ok")


def test_pfs0():
    names = [b"main\0", b"main.npdm\0"]; datas = [b"AAAA", b"BBBBBB"]
    strtab = b"".join(names); strtab += b"\0" * ((-len(strtab)) % 16)
    ents, off, noff = b"", 0, 0
    for n, d in zip(names, datas):
        ents += struct.pack("<QQII", off, len(d), noff, 0); off += len(d); noff += len(n)
    blob = struct.pack("<4sIII", b"PFS0", 2, len(strtab), 0) + ents + strtab + b"".join(datas)
    class M:  # in-memory source
        def read_at(s, o, n): return blob[o:o + n]
    p = container.PFS0(M())
    assert p.read("main") == b"AAAA" and p.read("main.npdm") == b"BBBBBB"
    print("pfs0 ok")


class FakeNSO:
    def __init__(self, words, base):
        self.base = base
        self.image = bytearray(0x1000 + len(words) * 4)
        for i, w in enumerate(words):
            struct.pack_into("<I", self.image, 0x1000 + 4 * i, w)
        self.text = (0x1000, 0x1000 + len(words) * 4)
        self.imports = {}
    def eh_function_starts(self): return []
    def reloc_text_pointers(self): return set()


def test_lifter():
    base = 0x100000
    prog = [0xD2800000,  # movz x0,#0
            0xD10043FF,  # sub sp,sp,#16
            0xF90003E0,  # str x0,[sp]
            0x91000400,  # add x0,x0,#1
            0xF100281F,  # cmp x0,#10
            0x54FFFFCB,  # b.lt back to add
            0x94000004,  # bl +16 (add100)
            0xF94003E1,  # ldr x1,[sp]
            0x910043FF,  # add sp,sp,#16
            0xD65F03C0,  # ret
            0x91019000,  # add x0,x0,#100
            0xD65F03C0]  # ret
    n = FakeNSO(prog, base)
    # image offset 0x1000 maps to guest base+0x1000; entry = base + 0x1000
    d = Path(tempfile.mkdtemp())
    recomp.recompile_image(n, d)
    entry = base + 0x1000
    (d / "tmain.cpp").write_text(f'''
#include "botw_rt.h"
#include <sys/mman.h>
void rt_mem_init();
int main(){{ rt_mem_init(); rt_register_all(); Ctx c; c.sp = 0x20000;
  rt_call(c, 0x{entry:x}ull); printf("x0=%llu sp=%llx\\n",(unsigned long long)c.x[0],(unsigned long long)c.sp); }}
''')
    exe = d / "t"
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-I", str(ROOT / "runtime"), "-I", str(d / "src"),
                        str(ROOT / "runtime/rt.cpp"), str(d / "tmain.cpp"), *map(str, (d / "src").glob("*.cpp")),
                        "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True)
    print(out.stdout.strip(), out.stderr.strip())
    assert "x0=110 sp=20000" in out.stdout
    print("lifter ok")


if __name__ == "__main__":
    test_xts_ctr(); test_lz4(); test_pfs0(); test_lifter()


def test_lifter_ops():
    base = 0x100000
    prog = [0xD2824681,  # movz x1,#0x1234
            0xD37CEC22,  # lsl x2,x1,#4
            0x8A010043,  # and x3,x2,x1
            0xEB02003F,  # cmp x1,x2
            0x9A82B024,  # csel x4,x1,x2,lt
            0xD10043FF,  # sub sp,sp,#16 (room)
            0xA9BF0BE1,  # stp x1,x2,[sp,#-16]!
            0xA8C11BE5,  # ldp x5,x6,[sp],#16
            0x9AC10847,  # udiv x7,x2,x1
            0x9B077C28,  # mul x8,x1,x7
            0xD65F03C0]
    n = FakeNSO(prog, base)
    d = Path(tempfile.mkdtemp())
    recomp.recompile_image(n, d)
    (d / "tmain.cpp").write_text(f'''
#include <initializer_list>
#include "botw_rt.h"
void rt_mem_init();
int main(){{ rt_mem_init(); rt_register_all(); Ctx c; c.sp = 0x20000; rt_call(c, 0x{base + 0x1000:x}ull);
  for (int i : {{1,2,3,4,5,6,7,8}}) printf("%llx ", (unsigned long long)c.x[i]); printf("sp=%llx\\n",(unsigned long long)c.sp); }}
''')
    exe = d / "t"
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-I", str(ROOT / "runtime"), "-I", str(d / "src"),
                        str(ROOT / "runtime/rt.cpp"), str(d / "tmain.cpp"), *map(str, (d / "src").glob("*.cpp")),
                        "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout.strip()
    print(out)
    assert out == "1234 12340 200 1234 1234 12340 10 12340 sp=1fff0", out
    print("lifter ops ok")


if __name__ == "__main__":
    test_lifter_ops()
