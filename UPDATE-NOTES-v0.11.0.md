# v0.11.0 — launcher consolidation and RomFS browser

- Declared `launcher/` as the sole Android application project and removed duplicate legacy Android project directories.
- Added `RomFsBrowserActivity` to browse the mounted plain RomFS in read-only mode.
- Added directory navigation, file metadata display, and a bounded 64-byte hex/ASCII preview.
- Added a RomFS browser entry point to the Game Files screen.
- Registered the browser activity in the canonical launcher manifest.
- Bumped Android app version to 0.11.0 (versionCode 11).

No decryption, extraction, or file modification was added. APK build and device testing have not been run in this environment.
