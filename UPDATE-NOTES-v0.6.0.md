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
