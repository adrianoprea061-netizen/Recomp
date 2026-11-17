#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mkdir -p launcher/app/src/main/cpp
mkdir -p launcher/app/src/main/java/dev/armrecomp/launcher
mkdir -p launcher/tests

cp -f "$SCRIPT_DIR/launcher/app/src/main/cpp/a64_lifter.h" launcher/app/src/main/cpp/a64_lifter.h
cp -f "$SCRIPT_DIR/launcher/app/src/main/cpp/a64_lifter.cpp" launcher/app/src/main/cpp/a64_lifter.cpp
cp -f "$SCRIPT_DIR/launcher/app/src/main/cpp/engine_jni.cpp" launcher/app/src/main/cpp/engine_jni.cpp
cp -f "$SCRIPT_DIR/launcher/app/src/main/cpp/CMakeLists.txt" launcher/app/src/main/cpp/CMakeLists.txt
cp -f "$SCRIPT_DIR/launcher/app/src/main/java/dev/armrecomp/launcher/NativeBridge.kt" launcher/app/src/main/java/dev/armrecomp/launcher/NativeBridge.kt
cp -f "$SCRIPT_DIR/launcher/tests/lifter_test.cpp" launcher/tests/lifter_test.cpp

echo "Native C++ AArch64->C++ lifter applied to Recomp-main/launcher/."
