"""Read-only RomFS access tests (image + folder backends, malformed inputs, >4 GiB offsets, concurrency)."""
import os, subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent

def test_romfs():
    exe = Path(tempfile.mkdtemp()) / "romfs_test"
    san = ["-fsanitize=address,undefined", "-g"] if os.environ.get("SAN") else []
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-pthread", *san, "-I", str(ROOT / "runtime"), "-I", str(ROOT / "tests"), "-I", str(ROOT / "launcher/app/src/main/cpp"),
                        str(ROOT / "tests/romfs_test.cpp"), str(ROOT / "runtime/rt.cpp"), str(ROOT / "launcher/app/src/main/cpp/detect.cpp"),
                        str(ROOT / "launcher/app/src/main/cpp/pfs0.cpp"), "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
    sys.stdout.write("\n".join(l for l in out.stdout.splitlines() if l.startswith("FAIL") or "tests passed" in l) + "\n")
    assert out.returncode == 0, out.stdout[-3000:] + out.stderr[-1500:]
    print("romfs ok")

if __name__ == "__main__":
    test_romfs()
