# ARM Recomp Launcher

An Android ARM64 frontend prototype for managing user-provided game files and configuring a future game-specific static recompilation runtime.

## Current implementation

- Android file picker for `.nsp` files and private app storage.
- Folder picker for an extracted game-data directory.
- Persistent settings UI for internal resolution, output resolution preference, frame-rate cap, upscaling, anti-aliasing, compiler optimization, build worker count, ARM64 target and Vulkan driver preference.
- GitHub Actions workflow that builds a debug APK and uploads it as an artifact.

## Important engine status

**This repository does not yet contain a static recompiler or game runtime.** The `Build` page reports this instead of pretending to compile a game. A real recompilation implementation is game- and version-specific: it needs the corresponding recompiler/code generator, native runtime, graphics API translation layer, and supported input format. A generic encrypted NSP-to-ARM64 compiler does not exist.

The settings in this prototype are persisted as preferences, but do not change rendering or GPU drivers until a compatible runtime is integrated. Selecting a driver in an ordinary Android UI cannot replace the system driver; optional drivers need a runtime-specific loader and compatible driver binaries.

## Reference implementation

For a working example of on-device BOTW static recompilation, see [BOTWRecompAndroid](https://github.com/mamcjr/BOTWRecompAndroid). Its documented workflow supports specific game versions, expects extracted `exefs` and `romfs` data (not NSP/XCI or prod.keys), and includes its own recompiler, runtime, Vulkan renderer, resolution/upscaling settings and driver selector. It is a separate project; this launcher does not currently embed its engine.

## Build with GitHub Actions

1. Upload the contents of this repository to the root of a GitHub repository (make sure `.github/workflows/android.yml` is included).
2. Open **Actions** and run **Android APK** or push a commit to `main`/`master`.
3. Download the `arm-recomp-launcher-debug-apk` artifact from the completed workflow.

## Build locally

Open this folder in Android Studio and build with **Build → Build Bundle(s) / APK(s) → Build APK(s)**. The project uses Android Gradle Plugin 8.7.3, Gradle 8.9, JDK 17 and Android SDK 35.

## Target

- Android 8.0+ (API 26+)
- `arm64-v8a` is the intended future native runtime ABI; the current Java-only prototype can be built for Android's configured ABIs.

## License

MIT. See [LICENSE](LICENSE).
