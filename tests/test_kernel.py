"""Kernel HLE tests (threads, events, mutex/condvar arbitration, address arbiter, sm: IPC, process exit)."""
import subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent

def test_kernel():
    exe = Path(tempfile.mkdtemp()) / "kernel_test"
    san = ["-fsanitize=address,undefined", "-g"] if __import__("os").environ.get("SAN") else []
    r = subprocess.run(["g++", "-std=c++17", "-O1", "-w", "-pthread", *san, "-I", str(ROOT / "runtime"), "-I", str(ROOT / "tests"),
                        str(ROOT / "tests/kernel_test.cpp"), str(ROOT / "runtime/rt.cpp"), "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:3000]
    out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    sys.stdout.write("\n".join(l for l in out.stdout.splitlines() if l.startswith("FAIL") or "tests passed" in l) + "\n")
    assert out.returncode == 0, out.stdout[-2500:] + out.stderr[-1500:]
    print("kernel ok")

if __name__ == "__main__":
    test_kernel()
