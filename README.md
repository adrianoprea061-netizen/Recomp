# ARM Recomp Launcher v0.4.0

Android ARM64 launcher prototype with an integrated, read-only NSP/PFS0 package-directory reader and local graphics/build preferences.

## What works in this version

- Import an `.nsp` file through Android's Storage Access Framework.
- Copy the selected file into the app's private `game-library` directory.
- Parse the public PFS0 header, file-entry table and filename string table.
- Validate entry bounds against the package size.
- List package filenames and sizes; count `.nca` and `.tik` entries.
- Save graphics and build preferences locally (resolution scale, output resolution, FPS preference, upscaler preference, AA preference, optimization preference, worker preference and driver preference).
- Select an extracted game folder for a future engine integration.

## Important limitations

The NSP reader only reads the public container directory. It does **not** decrypt NCA content, extract protected executables, install game content, or bypass platform security. Metadata stored inside encrypted NCA files may not be readable. A PFS0 listing is not enough to recompile a game.

The actual game recompiler and native runtime are **not integrated into this launcher build**. Static recompilation is game- and version-specific; it requires a compatible recompiler, supported executable inputs, generated native code and the matching runtime. The current Build screen reports this limitation instead of pretending to compile a game.

The graphics/driver options are saved preferences only. They do not change rendering until a compatible native renderer/runtime consumes them. Android apps cannot replace the system GPU driver globally; optional drivers require explicit support in the runtime.

## Build with GitHub Actions

1. Upload the repository contents to GitHub, including `.github/workflows/android.yml`.
2. Push to `main`/`master`, or run **Actions → Android APK → Run workflow**.
3. Download the `arm-recomp-launcher-debug-apk` artifact from the successful run.

## Build locally

Open the repository root in Android Studio, allow Gradle sync, then run **Build → Build APK(s)**. The debug APK is written to `app/build/outputs/apk/debug/app-debug.apk`.

## Package format note

This version supports NSP files whose package directory begins with a standard PFS0 header at byte offset zero. Unsupported or non-PFS0 layouts are retained in the library and reported as unreadable; no content decryption is attempted.
