# ARM Recomp Launcher v0.2.0

Android Studio project scaffold for an on-device ARM64 recompilation launcher.

## Added in v0.2.0
- SAF file selection for NSP, firmware, prod.keys, and an assets directory.
- Persistable read permissions so selected documents can remain available after app restarts.
- On-device checks for selected file access and basic metadata.
- Read-only PFS0 directory listing for NSP containers.
- Recompilation job preparation screen for authorized, already-decrypted assets or homebrew project data.
- CMake/JNI bridge compiled for arm64-v8a.
- GitHub Actions debug APK workflow.

## Important scope
This project does not contain an NCA decryptor, Nintendo key processing, firmware decryption, or protected-content extraction. It does not read or display prod.keys contents. User-selected firmware and key files are currently only checked for selection/access metadata.

The recompiler itself is not yet integrated. The JNI native library is a placeholder. A working static recompiler requires a compatible, licensed game-specific engine source, its native dependencies, exact input layout, and device build configuration.

## Build
Open this directory in Android Studio. Use JDK 17, Android SDK Platform 35, NDK 27.2.12479018, and CMake 3.22.1. Build > Build APK(s), or push to GitHub and run the Android debug APK workflow.

Package: `dev.armrecomp.launcher`
Min SDK: 26
Target/compile SDK: 35
Native ABI configured: arm64-v8a
