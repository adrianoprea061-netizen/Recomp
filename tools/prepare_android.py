"""Copy generated C++ files into the Android app's native source directory.
Usage: python tools/prepare_android.py OUT_DIR
The generated executable image remains separate from the APK.
"""
import shutil, sys
from pathlib import Path

if len(sys.argv) != 2:
    raise SystemExit("usage: python tools/prepare_android.py OUT_DIR")
out = Path(sys.argv[1]).resolve()
src = out / "src"
if not src.is_dir():
    raise SystemExit(f"missing generated source directory: {src}")
dst = Path(__file__).resolve().parents[1] / "app/src/main/cpp/generated"
if dst.exists():
    shutil.rmtree(dst)
shutil.copytree(src, dst)
files = sorted(dst.glob("*.cpp"))
print(f"Copied {len(files)} generated C++ files to {dst}")
print("Copy image.bin separately to the app's external files directory; it is not embedded in the APK.")
