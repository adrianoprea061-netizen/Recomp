"""SVC layer test: lifted `svc` instructions run against the HLE implementation on the host."""
import subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from botw_recomp import recomp
from tests.test_all import FakeNSO

ROOT = Path(__file__).resolve().parent.parent
def svc(n): return 0xD4000001 | n << 5

def test_svc():
    prog = [
        0xD2A00401,        # movz x1,#0x20,lsl #16   (2 MiB)
        svc(0x01),         # SetHeapSize -> x1 = heap base
        0xAA0103F3,        # mov x19,x1
        0x910003E0,        # mov x0,sp               (MemoryInfo buffer)
        0xAA1303E2,        # mov x2,x19
        svc(0x06),         # QueryMemory
        svc(0x1E),         # GetSystemTick
        0xAA0003F4,        # mov x20,x0
        0xD2800081,        # movz x1,#4              (HeapRegionAddress)
        0xD2800002, 0xD2800003,
        svc(0x29),         # GetInfo
        0xAA0103F5,        # mov x21,x1
        svc(0x04),         # MapMemory -> not implemented, must stop with a clear error
        0xD65F03C0]
    d = Path(tempfile.mkdtemp()); base = 0x100000
    recomp.recompile_image(FakeNSO(prog, base), d)
    (d / "tmain.cpp").write_text(f'''
#include "botw_rt.h"
int main(){{ rt_mem_init(); rt_hle_reset(); rt_region_add("image", 0x{base:x}, 0x2000, 7); rt_register_all(); Ctx c; c.sp = 0x20000; rt_prepare_main_thread(c);
  try {{ rt_call(c, 0x{base + 0x1000:x}ull); printf("returned?\\n"); }} catch (const std::exception& e) {{ printf("STOP %s\\n", e.what()); }}
  printf("x19=%llx x20nz=%d x21=%llx qbase=%llx qsize=%llx qperm=%x\\n", (unsigned long long)c.x[19], c.x[20] != 0, (unsigned long long)c.x[21],
         (unsigned long long)rt_ld<uint64_t>(0x20000), (unsigned long long)rt_ld<uint64_t>(0x20008), rt_ld<uint32_t>(0x20018));
  printf("%s\\n", rt_diag_json().c_str());
}}''')
    exe = d / "t"
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-pthread", "-fsanitize=address,undefined", "-I", str(ROOT / "runtime"), "-I", str(d / "src"),
                        str(ROOT / "runtime/rt.cpp"), str(d / "tmain.cpp"), *map(str, (d / "src").glob("*.cpp")),
                        "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True)
    assert out.returncode == 0, out.stderr[-1500:]
    lines = out.stdout.strip().splitlines()
    assert lines[0].startswith("STOP [svc] 0x4 MapMemory not implemented"), lines[0]
    assert lines[1] == "x19=40000000 x20nz=1 x21=40000000 qbase=40000000 qsize=200000 qperm=3", lines[1]
    j = lines[2]
    assert '"name":"heap","start":1073741824,"size":2097152,"perm":3' in j and '"name":"SetHeapSize","count":1' in j
    assert '"last_svc":4' in j and 'MapMemory not implemented' in j, j
    print("hle svc ok")

def test_lifted_threads():
    """Recompiled guest code creates a thread with the RAW svc ABI, starts it, and joins it."""
    prog = [
        0xD2A00201,   # 0  movz x1,#0x10,lsl #16
        0xF2820981,   # 1  movk x1,#0x104c           (thread entry = base+0x1000+19*4)
        0xD2800EE2,   # 2  movz x2,#0x77             (arg)
        0xD2A5E003,   # 3  movz x3,#0x2f00,lsl #16   (stack top)
        0xD2800584,   # 4  movz x4,#44               (priority)
        0xD2800005,   # 5  movz x5,#0                (core)
        svc(0x08),    # 6  CreateThread -> w1 = handle
        0x2A0103F3,   # 7  mov w19,w1
        0x2A1303E0,   # 8  mov w0,w19
        svc(0x09),    # 9  StartThread
        0xB90003F3,   # 10 str w19,[sp]
        0x910003E1,   # 11 mov x1,sp
        0xD2800022,   # 12 movz x2,#1
        0x92800003,   # 13 movn x3,#0                (timeout = -1)
        svc(0x18),    # 14 WaitSynchronization
        0xD28A0006,   # 15 movz x6,#0x5000
        0xB94000D4,   # 16 ldr w20,[x6]
        0xD65F03C0,   # 17 ret
        0x94000001,   # 18 bl +4  (never executed; makes the thread entry a discovered function)
        0xD28A0006,   # 19 movz x6,#0x5000           <- thread entry
        0xB90000C0,   # 20 str w0,[x6]
        svc(0x0A),    # 21 ExitThread
        0xD65F03C0,   # 22 ret
    ]
    d = Path(tempfile.mkdtemp()); base = 0x100000
    recomp.recompile_image(FakeNSO(prog, base), d)
    (d / "tmain.cpp").write_text(f'''
#include "botw_rt.h"
int main(){{ rt_mem_init(); rt_hle_reset(); rt_register_all(); Ctx c; c.sp = 0x20000; rt_prepare_main_thread(c);
  rt_call(c, 0x{base + 0x1000:x}ull);
  printf("x20=%llx x0=%llx\\n", (unsigned long long)c.x[20], (unsigned long long)c.x[0]);
  rt_shutdown(500);   // let the child finish its exit path before reading the counters
  printf("%s\\n", rt_diag_json().c_str());
}}''')
    exe = d / "t"
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-pthread", "-fsanitize=address,undefined", "-I", str(ROOT / "runtime"), "-I", str(d / "src"),
                        str(ROOT / "runtime/rt.cpp"), str(d / "tmain.cpp"), *map(str, (d / "src").glob("*.cpp")), "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    assert out.returncode == 0, out.stderr[-1500:]
    lines = out.stdout.strip().splitlines()
    assert lines[0] == "x20=77 x0=0", lines[0]        # the thread ran with x0 = arg and main joined it (WaitSynchronization result 0)
    assert '"threads":{"created":1,"started":1,"alive":0}' in lines[1], lines[1]
    print("lifted threads ok")

if __name__ == "__main__":
    test_svc()
    test_lifted_threads()
