# v0.13.0 — on-device dump workspace

- Added a **Build workspace on this device** action for already-decrypted dump folders.
- Recursively scans a SAF folder, stages plain `main`, `sdk`, `subsdk0`, `romfs.bin`, NPDM, and source/header assets into app-private storage.
- Checks the `NSO0` header on `main`; reports presence of expected assets and C++ sources.
- Writes a build manifest and machine-readable input status.
- Does not inspect/decrypt NCA files, read keys, or claim to compile or launch a native port.

## Known limitations
This release implements device-side import, staging, and validation—not the NSO lifter or a runtime C++ compiler. Full native recompilation and BOTW execution still require those components plus game-facing Horizon, graphics, audio, and input implementations.
