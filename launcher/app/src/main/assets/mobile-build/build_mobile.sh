#!/data/data/com.termux/files/usr/bin/bash
set -Eeuo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
SRC="$ROOT/src"
RUNTIME="$ROOT/runtime"
OBJ="$ROOT/build/obj"
OUT="$ROOT/build/libarmrecomp_game.so"
LOG="$ROOT/build/build.log"
mkdir -p "$OBJ"
exec > >(tee "$LOG") 2>&1

echo "ARM Recomp Launcher: complete on-device ARM64 module build"
echo "This build includes generated game code AND the current experimental runtime (rt.cpp + HLE includes)."
echo "Build directory: $ROOT"

if ! command -v clang++ >/dev/null 2>&1; then
  echo "ERROR: clang++ is missing. In Termux run: pkg update && pkg install clang binutils"
  exit 2
fi
if ! command -v readelf >/dev/null 2>&1 && ! command -v llvm-readelf >/dev/null 2>&1; then
  echo "WARNING: readelf is unavailable; ELF verification will be skipped. Install binutils for verification."
fi
MACHINE="$(clang++ -dumpmachine 2>/dev/null || true)"
echo "Compiler target: ${MACHINE:-unknown}"
case "$MACHINE" in
  aarch64*android*) ;;
  *) echo "ERROR: Termux clang is not targeting Android ARM64 (expected aarch64...android)."; exit 3 ;;
esac

for required in "$SRC/table.cpp" "$SRC/functions.h" "$RUNTIME/botw_rt.h" "$RUNTIME/rt_simd.h" "$RUNTIME/rt.cpp" "$RUNTIME/rt_kernel.inc" "$RUNTIME/rt_romfs.inc" "$ROOT/module_entry.cpp" "$ROOT/image.bin"; do
  if [ ! -f "$required" ]; then echo "ERROR: missing required input: $required"; exit 4; fi
done
shopt -s nullglob
SOURCES=("$SRC"/part_*.cpp)
if [ "${#SOURCES[@]}" -eq 0 ]; then echo "ERROR: no generated src/part_*.cpp files found."; exit 5; fi
SOURCES+=("$SRC/table.cpp" "$RUNTIME/rt.cpp" "$ROOT/module_entry.cpp")

INDEX=0
OBJECTS=()
for SOURCE in "${SOURCES[@]}"; do
  INDEX=$((INDEX + 1))
  BASE="$(basename "$SOURCE")"
  OBJECT="$OBJ/${INDEX}_${BASE}.o"
  echo "[$INDEX/${#SOURCES[@]}] Compiling $BASE"
  clang++ -std=c++17 -O1 -g0 -fPIC -fno-strict-aliasing \
    -I"$RUNTIME" -I"$SRC" -c "$SOURCE" -o "$OBJECT"
  OBJECTS+=("$OBJECT")
done

echo "Linking shared module..."
clang++ -shared -Wl,-z,defs -Wl,-soname,libarmrecomp_game.so \
  "${OBJECTS[@]}" -llog -o "$OUT"

if command -v llvm-readelf >/dev/null 2>&1; then
  llvm-readelf -h "$OUT" | grep -E 'Class:|Data:|Type:|Machine:' || true
elif command -v readelf >/dev/null 2>&1; then
  readelf -h "$OUT" | grep -E 'Class:|Data:|Type:|Machine:' || true
fi

if [ ! -s "$OUT" ]; then echo "ERROR: compiler did not produce a non-empty module."; exit 6; fi
echo "SUCCESS: $OUT ($(wc -c < "$OUT") bytes)"
echo "Next: import this .so in ARM Recomp Launcher. Keep the matching image.bin in the app workspace."
echo "A successful build does not mean BOTW can boot; runtime services and rendering are still incomplete."
