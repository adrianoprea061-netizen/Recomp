# v0.19.0 — Complete the phone-side module link

- The Termux build package now exports the actual current runtime sources: `rt.cpp`, `rt_kernel.inc`, and `rt_romfs.inc`, alongside `botw_rt.h` and `rt_simd.h`.
- The local build compiles generated function chunks, the registration table, the module entry point, and `rt.cpp`.
- The linker now uses `-Wl,-z,defs` instead of allowing unresolved shared-library symbols, and links Android logging with `-llog`. This catches missing runtime symbols at build time instead of producing a module likely to fail at `dlopen`.
- Guided Setup labels the operation as phone-side compilation and clarifies that no PC or remote build service is used for the game module build. Termux remains a one-time local dependency.

## Limits

This does not embed Clang in the APK. It uses Termux's on-device Clang. It also does not complete the GPU renderer, shader translation, full Horizon OS services, audio, input, or BOTW startup. Successful compilation is not proof of game compatibility or playability.
