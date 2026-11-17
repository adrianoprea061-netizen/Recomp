# Update notes — v0.15.0

## Integrated from the supplied Gemini ZIP
- Added `GuidedSetupActivity`, accessible from the main screen.
- Added SAF pickers for an already-decrypted ExeFS folder, one RomFS image, or split RomFS parts.
- Validates `main`, `sdk`, and `subsdk0` as NSO0 files before staging.
- Copies ExeFS files into app-private storage and joins split RomFS parts in natural filename order.
- Uses the existing native `NativeBridge.analyzeNso()` implementation on the staged `main` file.
- Writes `SETUP-MANIFEST.txt`, `NSO-ANALYSIS.txt`, and `setup-status.txt`.
- Includes progress reporting, cancellation checks, storage-space estimation, and cleanup of incomplete workspaces.

## Deliberately not integrated
- The `prod.keys` / NSP / XCI decrypt-and-merge route. This launcher remains limited to already-decrypted files.
- Gemini's replacement `NativeBridge.kt`, `engine_jni.cpp`, and `GameFilesActivity.kt`. Those would overwrite existing working launcher APIs/screens.
- The supplied JNI "decrypt", "unpack", "lift", and "compile" functions. Inspection showed they only report simulated progress and return success; they do not produce the promised output files or compiled library.
- The supplied manifest, which would have removed the existing launcher activity declaration and changed backup settings.

## Verification
- Source archive contents and integration diff reviewed.
- ZIP integrity checked after packaging.
- Full Android/Gradle build and device test not run: this environment does not have Gradle, the Android SDK, or the Android NDK installed.
- The guided setup uses the existing native NSO analyzer; it does not add instruction-to-C++ lifting or runtime compilation.
