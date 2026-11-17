# Update notes — v0.16.0

## On-device NSO-to-C++ integration
- Connected the existing native `liftNsoToCppProject()` implementation to Guided Setup through `NativeBridge.liftNsoToCpp()`.
- Added an opt-in C++ generation checkbox, off by default because translation can require substantial time and storage.
- When enabled, the app processes the staged, already-decrypted `main` NSO and streams progress to the setup screen. Cancellation is forwarded to the native lifter.
- Generated outputs are placed in `files/gemini-guided-setup/native-project/`: relocated `image.bin`, C++ chunks under `src/`, `functions.h`, `table.cpp`, `imports.txt`, and `LIFT-REPORT.txt`.
- Added a durable lift report with build ID, image size, function count, instruction counts, unsupported-opcode histogram, and decoder coverage.
- Setup status distinguishes generated C++ source from source compilation.

## Still not implemented
- No runtime C++ compiler or shared-library loader is integrated. Generated C++ is not compiled by the app.
- No complete BOTW boot path, GPU renderer, shader translator, audio output, controller input, or full Horizon service set.
- Lifter support is partial. Unsupported instructions emit runtime traps; discovered function boundaries and translated semantics still require validation against real executables.
- Decoder coverage is not semantic correctness or game compatibility.
- No NSP/NCA decryption or key handling was added.

## Verification
- Host-compiled the native AArch64 lifter and ran `launcher/tests/lifter_test.cpp`; ADD, scalar FP, NEON, LSE atomic and RET checks passed.
- Full Android/Gradle build and Poco F7 test were not run because Gradle and the Android SDK/NDK are unavailable in this environment.
