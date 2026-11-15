"""Copy recompiler output into an Android project (the APK never contains game data).

usage: python tools/prepare_android.py out/                      # legacy android/ project (dev.botwrecomp)
       python tools/prepare_android.py out/ --target launcher    # single-APK launcher/ project (dev.armrecomp.launcher)

Then build:  cd launcher && gradle assembleDebug     (or cd android && gradle wrapper && ./gradlew assembleDebug)
Device:      adb install -r <apk>
             adb push out/image.bin /sdcard/Android/data/<package>/files/image.bin
Do not commit the generated/ folder: it is derived from the game and huge (it is in .gitignore)."""
import argparse, shutil
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--target", choices=["android", "launcher"], default="android")
a = ap.parse_args()
root = Path(__file__).resolve().parent.parent
sub = {"android": "android/app/src/main/cpp/generated", "launcher": "launcher/app/src/main/cpp/generated"}[a.target]
pkg = {"android": "dev.botwrecomp", "launcher": "dev.armrecomp.launcher"}[a.target]
dst = root / sub
if dst.exists():
    shutil.rmtree(dst)
shutil.copytree(Path(a.out) / "src", dst)
print(f"copied {len(list(dst.glob('*.cpp')))} source files -> {dst}")
print(f"image.bin stays on your PC; push it with:  adb push {a.out}/image.bin /sdcard/Android/data/{pkg}/files/image.bin")
