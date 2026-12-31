# Live reader binary handoff

## Current integration

The Android Projection Lab now uses a single in-app ARM64 reader and a binary stdout protocol. The native reader is built by Gradle/NDK from TEST_BLOCKS/th_live_reader_binary_probe.c, staged from APK assets, launched with Root, and consumed directly by ProjectionOverlayService.

No JSON/JSONL parsing, offline JSON snapshot picker, TCP listener, Termux compiler, or external telemetry producer remains in the APK path.

## Binary protocol v1

All values are little-endian:
- Frame header: 180 bytes. Magic 0x48544646 (FFTH), version 1, header size, status, PID, camera pointer, dictionary count, display dimensions, dirty bytes, View[16], Projection[16], viewport[4], entity count.
- Entity record: 40 bytes. Dictionary index, flags, root XYZ, effective height, radius, and center XYZ.
- A non-zero status frame contains only the header.

The C source has compile-time size assertions for both structures. Java validates magic/version/header length, status, entity count, and finite camera/entity values.

## Bounds acquisition

The reader uses the established read-only replication traversal and samples controller data per replicated PlayerNetwork:
- Legacy CharacterController wrapper: Player +0x388; cached native pointer: wrapper +0x08.
- Native height: +0x64; radius: +0x68; center XYZ: +0x6C/+0x70/+0x74.
- When Player +0xB10 override is active, effective height and center-Y come from Player +0xB14 and +0xB18.
- Requires valid UMA local/teammate flags, excludes local and teammates, and omits records with both height and radius <=0.02 (observed death/despawn collapse).
- PhysicalCCT mode is skipped rather than assigned invented center data.

The Java service builds an upright controller envelope using each entity's own center/height/radius, projects its eight corners with the captured camera matrices and viewport, then computes the 2D rectangle. This is a controller-derived envelope, not a skinned-mesh silhouette. The reader cadence is approximately 30 Hz.

## Verification status

Source integration has been committed, but compilation, APK packaging, and on-device runtime validation must be confirmed by the GitHub Actions result and a device test. Do not interpret a successful build as proof that every target entity exposes valid legacy controller data or that the projected envelope matches the rendered mesh.
