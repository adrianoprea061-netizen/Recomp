# ARM Recomp Launcher

The canonical Android application is **`launcher/`**. Do not create or maintain parallel Android app projects at the repository root.

- Android package: `dev.armrecomp.launcher`
- Android module: `launcher/app`
- Native runtime: `runtime/`
- Generated game translation sources: `launcher/app/src/main/cpp/generated/`
- Android CI workflow: `.github/workflows/android.yml` (builds from `launcher/`)

## Current status

The launcher includes Android file selection, read-only container metadata inspection, a read-only RomFS mount and browser, native runtime diagnostics, and an experimental recompiled-code entry point. The RomFS browser can navigate folders and display file metadata plus a 64-byte hex/ASCII preview. It does not modify, extract, or decrypt files.

This is **not yet a playable BOTW build**. The current tree still needs a complete ExeFS loading/initialization path, game-specific runtime/HLE coverage, GPU command translation/rendering, audio, and input integration. The Vulkan code is a capability probe, not a BOTW renderer.

## Build

Open `launcher/` as the Gradle project or run `gradle assembleDebug` from that directory with JDK 17 and Android SDK platform 35 installed. The GitHub Actions workflow also builds the debug APK from `launcher/`.

## Content handling

The app is intended for already-accessible, already-plain files. Container inspection is metadata-only. No protected-content decryption or key extraction is implemented by the Android launcher.


Current launcher details, Guided Setup, and the v0.18.0 mobile compilation workflow are documented in [`launcher/README.md`](launcher/README.md).


The v0.18.0 milestone adds an on-device compile option: the launcher exports generated C++ to shared storage and asks Termux to compile it locally with its ARM64 `clang++` toolchain. This requires Termux and its clang package; the compiler is not embedded in the APK. The older PC/NDK build script remains available. A successful module build does not complete the graphics, audio, input, Horizon services, or BOTW startup path. See `launcher/README.md` and `launcher/MOBILE-COMPILE-v0.18.0.md` for setup and limitations.
