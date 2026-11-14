"""Copy recompiler output into the Android project (the APK never contains game data).
usage: python tools/prepare_android.py out/
Then: cd android && gradle wrapper --gradle-version 8.7 && ./gradlew assembleDebug
      adb install -r app/build/outputs/apk/debug/app-debug.apk
      adb push out/image.bin /sdcard/Android/data/dev.botwrecomp/files/image.bin"""
import shutil, sys
from pathlib import Path

out = Path(sys.argv[1])
dst = Path(__file__).resolve().parent.parent / "android/app/src/main/cpp/generated"
if dst.exists():
    shutil.rmtree(dst)
shutil.copytree(out / "src", dst)
print(f"copied {len(list(dst.glob('*.cpp')))} source files -> {dst}")
print("image.bin stays on your PC; push it to the device with adb (see above).")
