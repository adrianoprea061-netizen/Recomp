# ARM Recomp Launcher 0.5.0

A single-module Android Studio project for ARM64 game-recompilation experiments. Open the repository root in Android Studio (JDK 17, Android SDK 35, NDK 27.0.12077973, CMake 3.22.1).

## Implemented in the Android app
- **Game Files screen:** version-profile selector, Copy / Use in place modes, Android Storage Access Framework folder selection, persisted folder access, and recursive copy into app-private external storage.
- **NSP inspection:** native 64-bit PFS0 directory reader; NCA payloads remain opaque.
- **Generated-code runner:** JNI entry point for an already-generated `image.bin` and generated function table.
- **Diagnostics:** device RAM and app PSS, OpenGL ES vendor/renderer/version, a live OpenGL surface timing test with FPS and worst frame time, native function count, guest virtual address map, SVC count, last SVC and last runtime error.
- **Build workflow:** host-side tests followed by an Android ARM64 debug APK build.

## Important limitations
- This is a game-specific recompilation experiment, not a general NSP-to-ARM64 converter or Switch emulator.
- The Game Files screen only stores or copies files the user can already access. It does not decrypt, unpack, or bypass protection on commercial game content.
- The Python NCA/key-handling code already present in the supplied repository has not been expanded or wired into the Android app by this update.
- The current Horizon SVC dispatcher deliberately reports unsupported calls with their exact SVC number and register arguments. Thread creation, synchronization, IPC, and service handles are **not yet implemented**. A guessed syscall implementation would risk corrupting game state; it must be matched against the exact target ABI and observed stop messages.
- The graphics timing view is an OpenGL ES diagnostic surface, not a Vulkan benchmark or game renderer. The Vulkan line reports Android's package-manager feature flag only.
- The guest address map is a virtual offset map for this runtime. Reserving a 4 GiB virtual range does not mean 4 GiB of physical RAM is committed.
- The native runtime has not been validated on the target Poco F7. The C++ runtime and host-side engine tests passed local checks; an Android APK build was not run because Gradle and the Android SDK are not installed in this environment.

## Build

```bash
gradle --no-daemon :app:assembleDebug
```

APK output: `app/build/outputs/apk/debug/app-debug.apk`.

To place generated C++ files from a prepared output directory into the app build:

```bash
python tools/prepare_android.py OUT_DIR
gradle --no-daemon :app:assembleDebug
```

The generated `image.bin` is kept separate from the APK and must be copied to the app's external-files directory. No game data is embedded in the APK.


## v0.6.0 thread HLE prototype
See `UPDATE-NOTES-v0.6.0.md` for the supported SVC subset and important semantic limitations. This is not a full Horizon kernel and does not guarantee game boot.

## v0.9.0 notes
Route 1 now walks the RomFS directory and file metadata using bounded `pread()` calls, reporting counts and a sample of paths without loading the full image into memory. It validates metadata links and file payload ranges. This is not yet a general RomFS file API or Horizon filesystem service. The selected `image.bin` remains file-descriptor-backed. ExeFS loading, graphics, audio, input, and game boot remain unfinished. See `UPDATE-NOTES-v0.9.0.md`.


## v0.10.0 notes
Route 2 now inspects a base NSP's PFS0 directory or an XCI's HEAD/HFS0 partition directory, including a bounded listing of the XCI secure partition when present. An update NSP can be inspected separately. The optional key-file picker records only a document reference; the app never opens or reads key contents. NCA payloads remain opaque: no decryption, extraction, title-key handling, or package merging is implemented. XCI/NSP inspection is metadata-only and does not produce Route 1 RomFS/ExeFS inputs. See `UPDATE-NOTES-v0.10.0.md`.
