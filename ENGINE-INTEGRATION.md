# Runtime integration status — 0.5.0

The Android project is now a single Gradle app module. It links the repository's IR interpreter, PFS0 reader, self-tests, guest runtime and generated C++ table through one ARM64 JNI library.

## Connected features
- Game Files setup UI with persistent SAF folder access and copy/in-place modes.
- Native PFS0 listing.
- `image.bin` runner and generated function count.
- Device/process memory, OpenGL ES renderer strings, live surface timing, virtual guest map and SVC failure diagnostics.

## Explicitly incomplete
`rt_svc` still fails closed and records the SVC number and argument registers. It does not emulate Horizon thread, mutex, condition-variable, IPC, event, or service-handle semantics. Those operations depend on the exact ABI and synchronization behavior expected by the target game. Do not mark these as supported until their contracts are implemented and covered by native tests.

The live surface test is OpenGL ES only. There is no Vulkan game renderer in this launcher.
