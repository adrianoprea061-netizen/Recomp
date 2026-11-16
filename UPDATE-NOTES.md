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


# Update notes (v3): read-only RomFS file access by path

Unzip at the repository root and overwrite.

## What is new
| Path | What |
|---|---|
| `runtime/rt_romfs.inc` (new), `runtime/botw_rt.h` | Read-only RomFS API for the runtime: `rt_romfs_mount_image / mount_dir / unmount / stat / read / read_guest / list`. Image backend (plain Switch-layout RomFS, UTF-8 names, `pread`, 64-bit offsets, only the metadata tables are loaded) and folder backend (extracted folder, symlinks never followed). Path rules: `/a//b/./c` normalises, `..` rejected, case-sensitive. Thread-safe, mount can be swapped while threads read. |
| `runtime/rt_kernel.inc` | **fsp-srv** (`SetCurrentProcess`, `OpenDataStorageByCurrentProcess`) and an **IStorage** object (`Read` through the IPC B-descriptor, `GetSize`, `Flush`) that serve the mounted RomFS image as a raw read-only storage, which is what the game's own RomFS code asks for. Everything else logs the command number. Diagnostics JSON gains a `romfs` object (reads, bytes, recent missed paths). |
| `launcher/` | `detect.cpp` recognises a plain RomFS image by strict header validation; JNI `mountRomFsImage / mountRomFsDir / romFsList / romFsStat / romFsRead`; `RomFsHelper` mounts what the Game Files screen remembered (image in place, copied image, or copied folder) before every run; Diagnostics shows RomFS counters and missed paths. |
| `romfs.cpp` (repo root) | **Bug fix in the v0.9.0 metadata walker**: it decoded names as UTF-16LE and rejected odd name lengths. Switch RomFS names are UTF-8, so it would have rejected every real image. |
| `tests/romfs_test.cpp`, `romfs_fixture.h`, `test_romfs.py`; `tests/kernel_test.cpp` | 50+ checks: lookups, reads, EOF clamping, UTF-8, malformed/cyclic/truncated images, >4 GiB offsets, folder backend, concurrent reads during remounts, guest-memory bounds, and the fsp-srv/IStorage IPC path end to end |
| `.github/workflows/launcher.yml` | runs `test_romfs.py` too (the file was missing from the uploaded repo; re-added) |

## A bug the tests caught
The new code includes `<unistd.h>`, which defines the macro `R_OK` (= 4). It silently rewrote every success code in the kernel layer from 0 to 4. The constant is now `KRES_OK`. If you add system headers to the runtime, watch for macro collisions like this.

## Limits
- A **folder** RomFS can be read by path, but cannot be served to the guest's own RomFS code (it needs a raw image: `romfs.bin`). Building a virtual image from a folder is not implemented.
- "Use in place" on a SAF folder works for a RomFS **image** (a file descriptor). By-path reads of a SAF folder need a JNI up-call into Kotlin and are not implemented; use Copy mode for folders.
- The fsp-srv command numbers (1 and 200) and the IStorage commands come from memory of the switchbrew documentation. If the game uses another entry point, the IPC log in Diagnostics shows its number.
- Android build and on-device test were not possible here.
