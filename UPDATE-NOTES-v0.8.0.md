# v0.8.0 — Route 1 file-backed groundwork

## Changes
- Added a native RomFS header inspector that accepts an Android document file descriptor and checks the 0x50-byte RomFS header and section bounds. This is a structural check, not a complete RomFS filesystem implementation.
- Added an fd-backed `image.bin` launch entry point. The Android app now retains the selected document URI and passes a file descriptor to native code rather than staging a second copy in app storage.
- Added an explicit RomFS inspection action to Route 1.
- Strengthened `tools/prepare_android.py`: it validates `src/table.cpp`, generated `part_*.cpp`, `image.bin`, and ExeFS `main`, `sdk`, `subsdk0`, then stages generated C++ into the CMake source directory and writes a manifest.
- Bumped Android app version to 0.8.0.

## Still not implemented
- RomFS directory/file traversal and the game's Horizon filesystem service layer.
- Correct ExeFS ELF/NSO loading and mapping of `main`, `sdk`, and `subsdk0` into guest memory.
- Complete AArch64 instruction coverage, imports, kernel behavior, IPC services, GPU command translation, audio, and input.
- End-to-end boot of the game on an Android device.

## Route 2
The UI can record selected container/key-file locations, but this build does not read key material, decrypt protected content, or merge encrypted packages. Use already-prepared Route 1 inputs.

## Verification
The Python test suite and host compilation of `runtime/rt.cpp` are run as local checks. The Android APK still requires an Android SDK/NDK build and device testing; no claim of a working BOTW boot is made.
