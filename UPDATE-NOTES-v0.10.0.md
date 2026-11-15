# v0.10.0 — Route 2 XCI/NSP metadata inspection

- Added a bounded, read-only HFS0 directory parser for XCI containers.
- Added XCI header validation (`HEAD` signature) and root HFS0 partition listing at the standard XCI root-partition location.
- When a `secure` partition is present and its HFS0 directory is readable, the report lists up to 40 entry names and sizes.
- Route 2 can inspect a base NSP (PFS0) or XCI (HFS0), and can inspect an update NSP separately.
- The key-file selection is optional and remains a presence/reference-only field. The application never opens or reads key material.
- No NCA decryption, title-key processing, protected-content extraction, package merging, or automatic conversion into Route 1 inputs is implemented.

## Verification
- Host C++ HFS0/XCI synthetic metadata test passed.
- Existing Python test suite: 6 passed.
- Android APK build and on-device validation were not performed in this environment.
