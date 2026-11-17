#!/usr/bin/env python3
"""Build generated recompiler C++ into an ARM64 Android module for ARM Recomp Launcher.

This compiles generated code on a PC with the Android NDK; it is not an on-device compiler.
"""
import argparse, os, pathlib, shutil, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def run(cmd, cwd=None):
    print("+", " ".join(map(str, cmd)), flush=True)
    subprocess.run(list(map(str, cmd)), cwd=cwd, check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("generated", help="Lifter output directory containing image.bin and src/")
    ap.add_argument("--ndk", default=os.environ.get("ANDROID_NDK_HOME") or os.environ.get("ANDROID_NDK_ROOT"),
                    help="Android NDK root (or set ANDROID_NDK_HOME)")
    ap.add_argument("--out", default="armrecomp-generated-arm64.so")
    ap.add_argument("--api", type=int, default=26)
    args = ap.parse_args()
    if not args.ndk:
        ap.error("Set ANDROID_NDK_HOME or pass --ndk")
    ndk = pathlib.Path(args.ndk).resolve()
    toolchain = ndk / "build/cmake/android.toolchain.cmake"
    if not toolchain.is_file():
        ap.error(f"Android NDK CMake toolchain not found: {toolchain}")
    generated = pathlib.Path(args.generated).resolve()
    src = generated / "src"
    if not (generated / "image.bin").is_file() or not (src / "table.cpp").is_file() or not (src / "functions.h").is_file():
        ap.error("Expected image.bin and src/table.cpp + src/functions.h in the lifter output directory")
    parts = sorted(src.glob("part_*.cpp"))
    if not parts:
        ap.error("No generated part_*.cpp files found")
    with tempfile.TemporaryDirectory(prefix="armrecomp-android-module-") as td:
        build = pathlib.Path(td)
        cmake = [
            "cmake", "-S", str(ROOT / "tools/android-module"), "-B", str(build / "build"),
            f"-DCMAKE_TOOLCHAIN_FILE={toolchain}", "-DANDROID_ABI=arm64-v8a",
            f"-DANDROID_PLATFORM=android-{args.api}", "-DANDROID_STL=c++_shared",
            f"-DRECOMP_ROOT={ROOT}", f"-DGENERATED_DIR={src}",
        ]
        run(cmake)
        run(["cmake", "--build", str(build / "build"), "--config", "Release", "-j", str(os.cpu_count() or 2)])
        built = build / "build" / "libarmrecomp_game.so"
        if not built.is_file():
            raise RuntimeError("CMake completed but libarmrecomp_game.so was not produced")
        out = pathlib.Path(args.out).resolve()
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(built, out)
        print(f"Built: {out} ({out.stat().st_size} bytes)")
        print("Copy this ARM64 .so to the Android device, import it in the launcher, and keep image.bin in the app workspace.")

if __name__ == "__main__":
    main()
