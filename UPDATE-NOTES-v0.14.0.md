# ARM Recomp Launcher v0.14.0

## Added
- Native on-device NSO analyzer exposed through the Android JNI bridge.
- Validates the `NSO0` header and segment file bounds.
- Decompresses LZ4-compressed text/RO/data segments when the NSO flags indicate compression.
- Reports build ID, segment sizes, text instruction count, and heuristic AArch64 instruction-family counts.
- Saves the report as `NSO-ANALYSIS.txt` inside the app-private `device-build-workspace`.
- Main screen action renamed to **Analyze and prepare decrypted dump on-device**.

## Validation performed
- `nso_analyzer.cpp` compiled with host `g++ -std=c++17 -Wall -Wextra`.
- Ran a synthetic NSO fixture through the analyzer; header, segment sizes, build ID, instruction scan, and report output passed.
- Full Android Gradle/APK build was not run: this environment has no Gradle executable/wrapper or configured Android SDK/NDK.
- Poco F7 runtime test not performed.

## Limitations
This release performs static NSO segment and opcode-family analysis only. The family classification is heuristic. It does not yet discover reliable function boundaries, lift instructions into generated C++, bundle or invoke an Android runtime compiler, or implement the full BOTW GPU/audio/input/Horizon runtime. It is not a playable BOTW native port.

No NSP/NCA decryption, key handling, or protected-content extraction was added.
