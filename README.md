# botw_recomp: static recompiler front-end (v0.1)

Turns **your own** legitimately dumped BOTW NSP into C++ that you can compile.
Nothing copyrighted or key-related is bundled. You supply:

- `prod.keys` dumped from your own console (Lockpick_RCM)
- your extracted firmware folder (`.nca` files)
- your base-game `.nsp` (and optionally the update `.nsp`)

## Use
    pip install -r requirements.txt
    python -m botw_recomp --keys prod.keys --firmware fw/ --nsp botw.nsp [--update botw_update.nsp] --out out/
    # quick test of the lifter on the first 2000 functions:
    python -m botw_recomp ... --limit 2000
    cmake -S out/runtime -B out/build && cmake --build out/build
    ./out/build/botw out/image.bin 8000000

Pipeline: NSP (PFS0) -> tickets/title key -> NCA header (AES-XTS) + section (AES-CTR)
-> ExeFS -> `main` NSO (LZ4, MOD0, relocations, imports) -> function discovery
(.eh_frame_hdr, BL targets, vtable pointers, tail calls) -> AArch64 -> C++.

## Status (be aware)
Verified by tests (`python tests/test_all.py`): XTS/CTR glue, LZ4, PFS0, and lifted integer
code compiled with g++ and executed (loops, calls, stack, csel, ldp/stp, udiv, mul).
**Not verified against a real NSP/keys** (none available while writing). Expect to fix
key-name/offset mismatches on first real run.

Not done yet:
- NEON/FP instructions (most of BOTW's math/physics): emitted as `RT_UNIMPL` and listed
  in the run summary, so you can see what to implement next.
- LSE atomics, system register writes.
- Update RomFS (BKTR patch section). ExeFS from the update works; base RomFS blob dump works.
- Other NSOs (`rtld`, `sdk`, `subsdk*`): only `main` is recompiled.
- All of Horizon: SVCs, nn:: services, NVN GPU, audio, input. `rt_svc` and import stubs abort.
  This is the bulk of the real work, and the same HLE layer would sit under your Android port.
- Personalized tickets: use a common-ticket NSP.
- Exclusive load/store is emulated with compare-and-swap, not a true monitor.

## Android (arm64-v8a, debug APK)
Needs Android Studio or SDK + NDK 26.1 + CMake 3.22 (installed via SDK Manager), JDK 17.

    python -m botw_recomp ... --out out/            # on your PC, with your own files
    python tools/prepare_android.py out/            # copies generated C++ into android/
    cd android && gradle wrapper --gradle-version 8.7 && ./gradlew assembleDebug
    adb install -r app/build/outputs/apk/debug/app-debug.apk
    adb push out/image.bin /sdcard/Android/data/dev.botwrecomp/files/image.bin

The APK contains only the runtime and the recompiled code; your game image stays outside it.
Without `prepare_android.py` it still builds (empty function table). Tap "Run recompiled main";
failures (unlifted instruction, unimplemented SVC/import) show in the app and in logcat (tag `botw_rt`).
The Android build itself is untested here (no SDK/NDK available); the C++ runtime is host-tested.
