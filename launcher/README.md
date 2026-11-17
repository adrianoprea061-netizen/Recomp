# ARM Recomp Launcher: single APK (v0.19.0)

One APK (`dev.armrecomp.launcher`) with a Kotlin launcher and one native library, `libarmrecomp_native.so`:

- `runtime/` (repository root, single source of truth): the recompiled-game runtime, FP/SIMD helpers and the SVC/HLE layer.
- `app/src/main/cpp/generated/`: the C++ your recompiler emitted for **your** dump. Built into the APK on your PC; never committed.
- `interp.cpp`, `pfs0.cpp`: IR interpreter and native PFS0 (NSP directory) reader from v0.3. Secondary to the recompiled path.
- `vk_probe.cpp`: Vulkan device/memory-heap probe (no rendering).
- `detect.cpp`: plain-header file recognition used by the Game files screen.

## Screens
- **Game files:** a TOTKDroid-style screen: pick the folder with your own extracted game files, choose *Use them in place* (Android folder permission, no copy) or *Copy them* (into the app's storage), then *Set up game files* scans it. Files are recognised by their plain headers only (NSO executables with build id, NPDM title id, NSP/XCI containers, RomFS folders). It never decrypts anything; `.nca` files are listed by name and never opened.
- **Main:** pick an NSP for metadata inspection or an already-accessible assets folder; run the engine self-test or recompiled-game test. No key or firmware import is offered.
- **Diagnostics & graphics test:** device and process RAM, GL ES / Vulkan info, a live Canvas surface test with FPS and worst frame time, the 4 GiB guest memory map, SVC call counts, last runtime error and guest debug output. Refreshes every second, also while the game runs.

## Build and test on a device
1. For development of the APK itself, Android Studio/Gradle/SDK/NDK are still needed somewhere to produce the APK. Once the APK is installed, the end-user game workflow (dump selection, lifting, C++ generation and native compilation) can run on the phone without a PC. The on-phone C++ compiler is supplied by Termux, not embedded in the APK.

`adb logcat -s armrecomp botw_rt botw_hle` shows the same messages.


## Fully phone-side ARM64 compilation (v0.19.0)
The Guided Setup screen exports generated C++ and the current runtime sources, then compiles them **on the Android phone** using Termux clang. No PC, remote build server, Android Studio or PC-side NDK is required. Termux is a one-time on-phone dependency: install it, run `pkg update && pkg install clang binutils`, then `termux-setup-storage`; enable Termux's **Allow external apps to run commands** option. After C++ generation, tap **Compile generated C++ + runtime on this phone** and choose a folder under internal shared storage (for example `Download`). The script compiles generated translation units plus `runtime/rt.cpp` (which includes the current kernel and RomFS HLE implementation), links the shared library with Android logging, and rejects unresolved symbols. It creates `build/libarmrecomp_game.so`; import it using the main screen's compiled-module button.

Compilation is local to the phone and may be slow or memory-intensive. This is not a compiler embedded in the APK: Termux supplies clang. The runtime is still experimental and lacks complete Horizon services, Vulkan rendering/shader translation, audio, controller input and game startup compatibility. A successful compile is not a playable BOTW port.

## Known limits
Threads, events, mutex / condition-variable arbitration, the address arbiter and IPC to `sm:` exist, but no game-facing services (fs, hid, vi, nvdrv, audio, ...) and no graphics or audio output, so a real game stops at the first service it asks for. The Diagnostics screen shows exactly which one under "IPC / services". The lifter covers integer ops, scalar FP and a NEON subset; the recompiler prints what is still not lifted.


## NSP readiness in v0.12.0
The NSP inspector reports the PFS0 directory and classifies entries by filename. Standard NSPs containing NCA archives are not converted into `romfs.bin` by this app. Use the Game Files screen to import already-accessible RomFS and ExeFS assets. This app does not decrypt or unpack protected NCA content.


## On-device NSO analysis (v0.14.0)
The on-device workspace step now invokes the native analyzer on a staged `main` file with a valid `NSO0` header. It validates segment bounds, decompresses NSO LZ4 segments when flagged, reports segment sizes/build ID, and counts approximate AArch64 instruction families in the text segment. The report is saved as `NSO-ANALYSIS.txt` in the app-private workspace. This is static analysis only: it does not yet discover reliable functions, translate instructions into C++, compile native code at runtime, or launch BOTW. The opcode-family classification is heuristic and must not be treated as a support percentage.

## On-device dump staging (v0.13.0)
The main screen now includes **Build workspace on this device (decrypted dump)**. Select a folder through Android's Storage Access Framework. The app recursively scans it, stages relevant plain files into app-private storage, checks the `NSO0` header on `main`, and writes `BUILD-MANIFEST.txt` plus `build-status.txt`. It never opens NCA payloads or reads keys.

This is the input-staging/validation phase only. Runtime NSO-to-C++ lifting and compiling generated code at runtime are not implemented in this version: the APK does not bundle a host-style LLVM/Clang toolchain, and the game-facing GPU/audio/Horizon services are incomplete. A successful staging report must not be interpreted as a built or playable game.


## Guided decrypted-dump setup (v0.15.0)
The main screen now opens a separate guided setup activity. It accepts an already-decrypted ExeFS folder containing `main`, `sdk`, and `subsdk0`, plus either a single RomFS image or multiple split RomFS parts. The app checks the three NSO0 headers, estimates required storage, copies ExeFS into app-private storage, joins selected RomFS parts in natural filename order, runs the existing static NSO analyzer on `main`, and writes `SETUP-MANIFEST.txt` and `NSO-ANALYSIS.txt`.

Only the already-decrypted dump route from the supplied setup bundle was integrated. The NSP/XCI + `prod.keys` route was intentionally not added. The Gemini bundle's native decrypt, unpack, lift, and compile JNI methods were progress-only placeholders: they did not actually decrypt data, write unpacked NSO output, generate C++ files, or create a shared library. They were not copied over the existing native engine. This version still does not produce a playable native BOTW port.


## Experimental on-device NSO lifting (v0.16.0)
The Guided Setup screen now offers an opt-in **Generate experimental C++ from main NSO** step. When enabled, the native AArch64 lifter processes the already-decrypted `main` NSO and writes `native-project/image.bin`, `native-project/src/part_*.cpp`, `functions.h`, `table.cpp`, `imports.txt`, and `LIFT-REPORT.txt` in app-private storage. Progress and cooperative cancellation are connected to the setup UI. The option is off by default because generated source can consume significant time and storage.

This is source generation only. The app does not compile the generated C++ into a shared library or load it at runtime. The lift report lists unsupported instruction groups; its decoder coverage is not a measure of semantic correctness. A generated project is not a playable BOTW port.
