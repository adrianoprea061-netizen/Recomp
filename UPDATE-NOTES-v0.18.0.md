# ARM Recomp Launcher v0.18.0 — On-device compilation

- Added a Guided Setup action to export generated C++ to shared internal storage.
- Added an optional Termux `RUN_COMMAND` bridge to run the build locally on the Android device.
- Added a sequential `clang++` build script that compiles generated chunks, the generated function table, and the module entry point into `libarmrecomp_game.so`.
- Bundled the required runtime headers and module entry source as APK assets for export.
- Added setup documentation, storage checks, architecture checks, and a build log.
- Bumped Android app version to 0.18.0 / versionCode 18.

## Verification status

Source and script structure were reviewed. The build script is syntax-checked with `bash -n`; the C++ module entry is host-compiled. A full Android Gradle build, Termux build on a physical phone, and `.so` load test were not possible in this environment. The feature is therefore implemented but requires device validation.

This is on-device compilation through Termux, not a compiler embedded in the APK. It produces a generated-code module only and does not complete the BOTW runtime or make the game playable.
