# FFTH Android Projection Lab

Android foreground overlay for the controlled Free Fire TH test environment.

## Live acquisition

The APK bundles an ARM64 native reader. It runs through the installed root manager, reads the replicated PlayerNetwork entities and camera frame, then streams fixed-size binary records through the process stdout pipe. There is no JSON, TCP socket, Termux compiler, or external telemetry process.

The reader runs at approximately 30 Hz and re-resolves the target PID, module bases, match context, and camera each frame. The binary protocol is versioned and little-endian:
- 184-byte frame header (FFTH, version 1).
- 40-byte entity record: dictionary index, validity flags, root XYZ, current controller height/radius, and center XYZ.
- Error frames contain the same fixed header with a non-zero status and no entity payload.

## Per-entity bounds

For each replicated PlayerNetwork entity:
- Require valid local/teammate classification; exclude the local player and teammates.
- Require the legacy CharacterController path (Player+0x388, managed native pointer +0x08).
- Read height native+0x64, radius native+0x68, center XYZ native+0x6C..+0x74.
- If Player height override +0xB10 is active, use Player+0xB14 and Player+0xB18 for effective height and center-Y.
- Exclude the observed death/despawn signature where height and radius both collapse to <=0.02.
- PhysicalCCT entities are omitted until their configured center path is integrated.

The overlay constructs an upright controller envelope from each entity's own center, height, and radius, projects its eight corners through the captured Unity View/Projection matrices and viewport, and takes the screen-space min/max. This is a controller envelope, not a skinned-mesh silhouette. It does not reuse local-player dimensions or fixed global dimensions.

## Build

Use JDK 17, Gradle 8.9, Android Gradle Plugin 8.7.3, Android SDK 35, and NDK 27.2.12479018:

    gradle --no-daemon assembleDebug

The APK contains assets/th_live_reader_binary_probe. Grant the app Root access and overlay permission before starting the live test.
