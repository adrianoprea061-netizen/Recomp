# v0.6.0 — Horizon thread/synchronization HLE prototype

This update adds a deliberately limited HLE subset to `runtime/rt.cpp`:

- `CreateThread` (0x08) and `StartThread` (0x09), using host `std::thread` and a per-thread guest CPU context.
- `ExitThread` (0x0A) and `SleepThread` (0x0B).
- `SignalEvent`, `ClearEvent`, `ResetSignal` (0x11, 0x12, 0x17) for event handles registered by a future event-creation implementation; no event-creation SVC is implemented yet.
- `CloseHandle` (0x16), `WaitSynchronization` (0x18), limited to known thread/event handles.
- `ArbitrateLock` / `ArbitrateUnlock` (0x1A / 0x1B) as host mutexes keyed by guest address.
- `GetSystemTick` (0x1E).

## Important limitations

This is a prototype compatibility layer, not a complete Horizon kernel. It does not yet implement thread priority/core affinity, process-wide-key waits, event creation, IPC/ports/services, shared memory, transfer memory, TLS module setup, robust timeout/cancellation semantics, or exact Horizon result codes and ownership semantics. The mutex implementation is a basic host mutex and does not reproduce Horizon's owner-word arbitration protocol. `WaitSynchronization` polls known objects and is not a full kernel wait queue. A real game may still stop or behave incorrectly. Verify each SVC against the target game's ABI and observed register values before relying on it.

The Android APK was not built in this environment. Native host compilation and tests should be run in CI; device testing is still required.

## v0.7.0 input workflow update

- Added a Route 1 screen for selecting a prepared `romfs.bin` document and an ExeFS folder. The ExeFS validator checks for `main`, `sdk`, and `subsdk0` entries.
- RomFS is retained as a Storage Access Framework URI; this selection flow does not copy the large file into app RAM or private storage.
- Added a Route 2 selection screen for base XCI/NSP, update NSP, and a key-file URI. It records selections and displays file names only.
- Route 2 does **not** read key contents, decrypt protected NCA data, unlock content, or merge packages. It is an input-selection placeholder, not an on-device decryptor.
- The selected RomFS URI is not yet wired into the native runtime's filesystem calls. Route 1 validation confirms presence only; actual game boot remains unverified.
