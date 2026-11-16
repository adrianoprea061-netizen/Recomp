# ARM Recomp Launcher v0.12.0

## NSP conversion-readiness diagnostics
- Expanded the read-only PFS0/NSP inspection report with counts for NCA, ticket, certificate, direct RomFS-like, and executable-like entries.
- Added an explicit readiness assessment explaining when the NSP contains NCA archives rather than a ready-to-mount `romfs.bin` and ExeFS set.
- Added next-step guidance in the Android UI to import an already-accessible RomFS image/folder and ExeFS files.
- Renamed the inspection action to make clear that it checks conversion readiness, not conversion itself.
- Bumped Android version to 0.12.0.

## Limitations
This is a metadata-only inspection. It does not decrypt or unpack NCA payloads, does not create `romfs.bin`, and does not claim that an NSP opened by another emulator is directly usable by this recompiler. A real BOTW runtime, executable loader, and graphics backend are still separate unfinished work.
