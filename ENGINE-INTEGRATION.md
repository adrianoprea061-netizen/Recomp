# Native engine integration status

This repository currently contains the Android launcher and a read-only PFS0 directory parser. It does not contain or link a game-specific static recompiler or native game runtime.

The upstream BOTWRecompAndroid project is a separate Breath of the Wild-specific Android port/application, not a generic NSP-to-ARM64 compiler or a drop-in library. Building its APK separately does not integrate its engine into this launcher. A real integration requires identifying and adapting its native build targets, JNI/API boundary, runtime asset expectations, game-version checks, and renderer lifecycle. Until that work is done and tested, this project deliberately reports the engine as not connected.

## Safe integration boundary

- NSP parser: reads PFS0 directory metadata and lists entries.
- Protected NCA payloads: remain opaque; no decryption or key extraction is implemented.
- Recompiler inputs: user-provided, already-accessible files for a supported game/version profile.
- Native output: only report success after an actual compiler/linker process produces a verified ARM64 artifact.
- Renderer preferences: persist now; only apply when the integrated runtime explicitly supports them.

## Suggested next engineering tasks

1. Choose one supported upstream engine and pin a known-good commit.
2. Confirm its license permits the intended integration and redistribution.
3. Identify whether it exposes a reusable library/JNI interface or only a standalone app.
4. Add a native CMake/NDK module and JNI bridge only after that interface is confirmed.
5. Connect validated, accessible game inputs to that engine's documented pipeline.
6. Pass resolution/FPS/driver preferences through supported runtime APIs, not UI-only settings.
7. Test on the target Snapdragon/Adreno device and report unsupported features explicitly.
