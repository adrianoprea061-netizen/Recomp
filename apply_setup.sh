#!/usr/bin/env bash
set -euo pipefail

# Run this script from the root of your Recomp-main repository after unzipping
# botw_setup_integration.zip into the repo root (or copy files directly).

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mkdir -p launcher/app/src/main/java/dev/armrecomp/launcher/setup
mkdir -p launcher/app/src/main/res/values
mkdir -p launcher/app/src/main/cpp

cp -f "$SCRIPT_DIR/launcher/app/src/main/AndroidManifest.xml" launcher/app/src/main/AndroidManifest.xml
cp -f "$SCRIPT_DIR/launcher/app/src/main/res/values/ids.xml" launcher/app/src/main/res/values/ids.xml
cp -f "$SCRIPT_DIR/launcher/app/src/main/java/dev/armrecomp/launcher/setup/"*.kt launcher/app/src/main/java/dev/armrecomp/launcher/setup/
cp -f "$SCRIPT_DIR/launcher/app/src/main/java/dev/armrecomp/launcher/NativeBridge.kt" launcher/app/src/main/java/dev/armrecomp/launcher/NativeBridge.kt
cp -f "$SCRIPT_DIR/launcher/app/src/main/java/dev/armrecomp/launcher/GameFilesActivity.kt" launcher/app/src/main/java/dev/armrecomp/launcher/GameFilesActivity.kt
cp -f "$SCRIPT_DIR/launcher/app/src/main/cpp/engine_jni.cpp" launcher/app/src/main/cpp/engine_jni.cpp

echo "All setup files copied into Recomp-main/launcher/."
echo "Ensure launcher/app/build.gradle.kts includes:"
echo '  implementation("androidx.work:work-runtime-ktx:2.9.1")'
echo '  implementation("androidx.documentfile:documentfile:1.0.1")'
