"""Copy recompiler output into this project. The APK never contains game data; image.bin stays on your PC.
usage: python tools/prepare_android.py out/     (out/ is the botw_recomp output folder)
then:  gradle assembleDebug   (builds the generated C++ into libarmrecomp_native.so)
       adb push out/image.bin /sdcard/Android/data/dev.armrecomp.launcher/files/image.bin
Do not commit app/src/main/cpp/generated/: it is derived from the game and is huge."""
import shutil, sys
from pathlib import Path

out = Path(sys.argv[1])
dst = Path(__file__).resolve().parent.parent / "app/src/main/cpp/generated"
if dst.exists():
    shutil.rmtree(dst)
shutil.copytree(out / "src", dst)
print(f"copied {len(list(dst.glob('*.cpp')))} source files -> {dst}")
