# Update notes (v2): FP/NEON lifter, Horizon kernel HLE, single-APK launcher with Game Files + Diagnostics

Unzip at the repository root and overwrite. This also **replaces the v0.6.0 HLE prototype in `runtime/rt.cpp`** (see "Why the v0.6.0 HLE was replaced"). Nothing here contains game data or keys.

## New / changed
| Path | What |
|---|---|
| `botw_recomp/a64fp.py` (new), `botw_recomp/a64.py` | Scalar FP, FP/SIMD loads/stores, NEON subset (list in the table below the notes) |
| `runtime/botw_rt.h`, `runtime/rt_simd.h` (new) | `Ctx` gains `vr[32][16]`, `fpcr/fpsr`; SIMD/FP helpers; kernel + diagnostics API |
| `runtime/rt.cpp`, `runtime/rt_kernel.inc` (new) | Horizon kernel HLE (included by rt.cpp, so existing builds that compile only `rt.cpp` keep working) |
| `launcher/` (new) | Single-APK Kotlin launcher: **Game files** screen, **Diagnostics & graphics test**, native engine |
| `.github/workflows/launcher.yml` (new) | Python + C++ tests, then builds the launcher APK |
| `tools/prepare_android.py` | `--target launcher` (default stays the old `android/` project) |
| `tests/test_fp.py`, `test_hle.py`, `test_kernel.py`, `kernel_test.cpp`, `__init__.py` | host tests (`SAN=1` runs them under ASan/UBSan) |
| `.gitignore` | ignores generated sources and `*.bin` |

## Kernel HLE (runtime/rt_kernel.inc)
Raw SVC ABI (what guest `svc` stubs pass), real wait queues, one kernel lock + condition variable.
- **Memory / process:** SetHeapSize, SetMemoryPermission/Attribute (accepted), QueryMemory, GetInfo, ExitProcess (from any thread), Break, OutputDebugString, GetSystemTick, GetProcessId.
- **Threads:** CreateThread, StartThread, ExitThread, SleepThread, priority / core-mask get+set, GetThreadId, CancelSynchronization. Host threads get 32 MiB stacks and their own TLS page. The main thread gets TLS registers and `x1` = its handle via `rt_prepare_main_thread`.
- **Sync:** CreateEvent (0x45, writable + readable handle), Signal/Clear/ResetSignal, CloseHandle, WaitSynchronization (threads and readable events, timeouts, cancel), **ArbitrateLock/Unlock** with the real owner-word protocol (tag | HasListeners handoff), **WaitProcessWideKeyAtomic / SignalProcessWideKey** (condition variables, mutex re-acquisition, timeout leaves the mutex released), WaitForAddress / SignalToAddress (types 0-2 / 0-1).
- **IPC:** ConnectToNamedPort("sm:"), SendSyncRequest with CMIF parsing of the TLS buffer, `sm:` Initialize / GetService, control messages (QueryPointerBufferSize, CloneCurrentObject[Ex]). **Every `GetService` currently answers "not registered" and logs the service name**, which is what you read in Diagnostics to see what the game needs first.
- Fail closed (precise message): MapMemory/UnmapMemory, shared/transfer/code memory, CreateSession/ReplyAndReceive, domains, SignalToAddress type 2, everything unlisted.

### Why the v0.6.0 HLE was replaced
It passed arguments in the libnx-wrapper style (`x0` = output pointer). Guest code executes the raw kernel ABI: CreateThread takes entry/arg/stack in x1..x3 and returns the handle in w1; WaitSynchronization takes the handle array in x1 and returns the index in w1; CreateEvent has no "initially signaled" argument. ArbitrateLock ignored the owner word that guest mutexes maintain in user space, which would deadlock or corrupt locks. Everything it implemented is kept, with the ABI fixed.

## Game Files screen
Folder picker with a persisted grant, *use in place* vs *copy*, and a scan that recognises files by their plain headers (`detect.cpp`: NSO + build id, NPDM + title id, PFS0/NSP directory, XCI, image.bin). It does not decrypt: `.nca` files are only counted. The recompiled runtime still loads `image.bin`; wiring it to read ExeFS/RomFS straight from the scanned folder is the next step.

## Verification status
- Run here: all Python tests (including real recompiled code creating and joining a guest thread), the C++ kernel tests (threads, events, mutex handoff, condvar, address arbiter, sm: IPC, ExitProcess from a child), launcher host tests; ASan/UBSan clean; kernel tests repeated for flakiness.
- Encodings in `test_fp.py` are hand-written from the Arm ARM; seven are cross-checked against known assembler output. No AArch64 assembler or hardware was available: treat NEON decoding as unverified until compared on a device.
- **Not compiled here:** the Kotlin code and the Gradle/NDK build (no Android SDK). Native launcher files were syntax-checked against stub JNI/Vulkan headers. If CI fails to compile, send me the log.
- The kernel follows switchbrew's documented ABI from memory; verify against real register values when the first game call fails. Not implemented: FRECPE/FRSQRTE family, LD2-4, TBL, half precision, FPSR flags, flush-to-zero, guest-visible services, graphics, audio.
