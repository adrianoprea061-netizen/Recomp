# ARM Recomp Launcher v0.17.0 — Generated ARM64 module pipeline

## Added
- PC-side `tools/build_android_module.py` build helper using the Android NDK and CMake.
- CMake target for generated `part_*.cpp` + `table.cpp` as an ARM64 Android shared module.
- Stable generated-module ABI v1 exports: `armrecomp_module_abi` and `armrecomp_module_register`.
- Android JNI loader using `dlopen`/`dlsym`, with ELF64 little-endian AArch64 ET_DYN checks, file-size bounds, ABI validation and process-lifetime module retention.
- Main screen actions to import a compiled `.so` into app-private storage and inspect module status.
- Runtime symbol export from `libarmrecomp_native.so` for generated code to resolve `rt_register`/`rt_call`.
- `c++_shared` selected for the app and generated module so both sides use a common C++ runtime.

## Build workflow
See `launcher/README.md`, section “Generated ARM64 module pipeline (v0.17.0)”. The NDK compilation occurs on a PC, not on the phone.

## Verification performed
- Python build helper passes `py_compile`.
- Generated-module CMake target successfully built on the host using a synthetic generated-code fixture.
- The resulting test module exports the required ABI symbols.
- `engine_jni.cpp` passes a host Clang syntax-only check using JNI headers and a stub Android log header.
- Full Android Gradle/NDK build and device loading were not run: this environment has no Android SDK/NDK or Gradle installation.
- The existing Python test suite did not complete within the execution time limit; no full-suite pass is claimed.

## Limitations
- This is not an on-device compiler. The NDK is required on a PC.
- A generated module is executable native code. Import only modules built from your own trusted generated source.
- Loading/registration does not guarantee generated-code correctness or successful game boot.
- Horizon service coverage, GPU renderer/shader translation, audio and controller support remain incomplete. BOTW is not playable yet.
