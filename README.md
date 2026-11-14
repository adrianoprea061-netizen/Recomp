# ARM Recomp Launcher — Android scaffold

This is a starter Android Studio project for the launcher discussed in chat.

## Included
- Android app shell and Android Storage Access Framework file picker.
- Read-only PFS0 directory parser that lists filenames and declared sizes from an NSP container.
- Firmware and keys file selection indicators only. Secret values are not read or displayed.
- C++/JNI ARM64 integration seam.
- GitHub Actions workflow to build and upload a debug APK.

## Not included
- No Nintendo firmware, keys, game content, NCA decryptor, or commercial game assets.
- No BOTW recompilation engine. The native bridge is a placeholder, not a functioning emulator or renderer.
- No claim that this scaffold is already integrated with BOTWRecompAndroid.

## Build
Open the folder in Android Studio, allow Gradle sync, then select Build > Build APK(s).
Alternatively push to GitHub and run the Android debug APK workflow from Actions. Download the APK from the workflow artifact.

Package: `dev.armrecomp.launcher`
Minimum Android: 8.0 / API 26
Compile and target SDK: 35
Java/Kotlin: 17

PFS0 inspection parses only the container directory. NCA payloads are listed, not decrypted or extracted.
