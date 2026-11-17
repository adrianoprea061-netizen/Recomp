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


Current launcher details and v0.15.0 guided setup are documented in [`launcher/README.md`](launcher/README.md).


The v0.17.0 milestone adds `tools/build_android_module.py`, which uses an installed Android NDK on a PC to compile the lifter's generated C++ into an ARM64 shared module, and an Android loader that validates ABI v1 and registers the generated function table. It does not compile C++ on the phone and does not make the game playable. See `launcher/README.md` for the workflow and limitations.
