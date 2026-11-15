# v0.9.0 — Read-only RomFS metadata walker

- Added `romfs.cpp` / `romfs.h`, a bounded read-only parser for RomFS directory and file metadata.
- The parser walks the root directory, child-directory links, and child-file links using `pread()`; it does not load the multi-GB RomFS image into RAM.
- Validates header section ranges, metadata entry bounds, UTF-16LE name lengths, parent links, duplicate/cyclic links, and file payload ranges.
- Route 1's inspection screen now reports directory/file counts and up to 80 sample paths.
- Added a synthetic RomFS fixture test. All six Python test-suite tests pass, including compilation and execution of the native parser test.
- Android APK / NDK build and Poco F7 testing were not performed in this environment.

## Still missing

This parser is metadata inspection only. It does not yet expose a file-open/read API to the game runtime, implement Horizon filesystem IPC, load the ExeFS NSO/ELF modules, or provide GPU/audio/input services. This release is not a playable game build.
