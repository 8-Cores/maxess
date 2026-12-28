# TH World Position and Camera View Freshness Probe (2026-12-28)

## Purpose

One bounded, read-only runtime capture addresses the two remaining questions before relying on manual W2S:

1. Whether the established Candidate-A Transform position behaves as a world-space position when the hierarchy parent index is `-1`.
2. Whether the raw native Camera View matrix at `NativeCamera+0x60` tracks camera rotation, and how that behavior correlates with the View dirty byte at `+0x49E`.

This is a diagnostic probe, not a box renderer.

## Existing evidence reused

- Target: `com.dts.freefireth`, ARM32 / ELF32.
- Replication source: `MatchGame+0x6C`, enumerating active `PlayerNetwork` entries.
- Local PlayerNetwork pointer: `m_Match+0x94`, matched by pointer identity against the enumerated objects.
- Candidate-A Transform path: `PlayerNetwork+0x38 → managed Transform+0x08 → native Transform`; native hierarchy pointer `+0x1C`, transform index `+0x20`; hierarchy matrix-list base `+0x18`, parent-index base `+0x1C`.
- Candidate-A record stride: `0x30`; position tuple at record `+0x00/+0x04/+0x08`.
- Native Camera View: `+0x60`; Projection: `+0xA0`; View dirty byte: `+0x49E`; Projection dirty byte: `+0x49C`.
- Matrix storage and multiplication convention were previously established from the TH dump/binaries.

The prior controlled local-movement investigation already supports Candidate-A XYZ as spatial position with high confidence. This probe specifically tests root-parent behavior and cross-checks the local position against camera position inferred from the View matrix; it does not reopen the Transform offset discovery.

## Probe behavior

File: `FREEFIRE_PROJECT/TEST_BLOCKS/th_world_position_view_freshness_probe.c`

- Enumerates PlayerNetwork objects once in the first sample and reports each object's dictionary index, pointer, local-pointer identity, Candidate-A XYZ, and raw parent index.
- Counts parent index `-1` as a root candidate; it does not silently relabel other parent values.
- Resolves the native Camera on each sample and reads View, Projection, and both dirty bytes.
- Takes 24 samples at 250 ms intervals (about six seconds).
- Computes camera world position from the rigid View matrix using `cameraWorld = -Rᵀt`.
- For the positively identified local PlayerNetwork, reports local XYZ, its per-sample movement delta, inferred camera XYZ, and camera-to-local distance.
- Reports maximum element-wise View and Projection matrix deltas between adjacent samples, plus whether View changed while the current dirty byte was set or clear.
- Reports whether the native Camera pointer changed during the capture.

## User capture procedure

Keep the local player physically stationary throughout the six-second capture. Start the probe, gently rotate the camera during approximately the first three seconds, then stop rotating for the remaining three seconds. Do not move the local player during this test.

Termux build/run command is supplied in the conversation.

## Interpretation criteria

### Candidate world position / root behavior

Strong supporting observations would be:
- The local pointer matches exactly one enumerated PlayerNetwork.
- Its parent index is consistently `-1`.
- Other PlayerNetwork entries also report `-1` if they are independent roots.
- The local XYZ remains nearly constant while the player stands still.
- The inferred camera world position remains near the local XYZ, with a reasonably stable camera-to-local distance while the camera rotates.

A `-1` parent value alone is not enough to prove world-space semantics. The camera/local-position proximity is an independent geometric consistency check, not a direct call to Unity's `Transform.position` getter. Parent-buffer capacity and full hierarchy semantics are not independently decoded by this probe.

### View freshness

- During camera rotation, a meaningful View matrix delta is expected if the raw cache is being updated.
- After rotation stops, the View matrix should settle.
- The dirty-byte sequence must be interpreted together with matrix deltas. A set dirty byte does not by itself prove the matrix is stale, and a clear byte does not independently prove freshness.
- If View remains unchanged during deliberate camera rotation, or changes only after a dirty-state transition, preserve that distinction in the result rather than assuming the cache is current.

The probe never asks Unity to refresh the cache. It only observes the existing raw matrix and flags.

## Safety and limitations

- Read-only memory access through the existing driver interface.
- No target writes, Unity method calls, hooks, patches, cache refreshes, or overlay drawing.
- Camera-position inversion assumes the View matrix's upper-left 3×3 is a rigid rotation (as expected for a Unity camera view matrix).
- The transform index is bounded by a conservative diagnostic ceiling; the actual backing-buffer capacity is not read or asserted.
- Results are runtime observations for the tested session/build, not universal guarantees across game updates.

## Current status

Probe committed; runtime result pending. Do not promote raw Candidate-A XYZ to final world-space status solely from the parent sentinel. Review the returned root counts, local/camera distance stability, View deltas, and dirty-byte sequence together.


## Runtime capture interpretation (user-provided, 2026-12-28)

Capture completed successfully:
- PID 3662; `MatchGame=0x83994aa0`; local PlayerNetwork pointer `0x6ca82000).
- Replication dictionary count 45, backing array length 89, eight PlayerNetwork objects enumerated.
- All eight position reads succeeded; all eight reported raw parent index `-1`; the local pointer matched exactly one entry (dictionary index 19).
- Local Candidate-A XYZ began at `(1300.62756, 0.08369, 135.90236)) and ended at `(1289.26453, -0.03743, 119.79401)).
- Camera position inferred from the View matrix began at `(1300.14612, 0.93039, 136.99525)) and ended at `(1289.56067, 1.44174, 122.29374)).
- Camera/local distance ranged from 1.30544 to 2.99995 units. The local position changed materially (last reported per-sample delta 3.601398), so the prescribed stationary-player condition was not met; distance stability cannot be used as a controlled stationary check.
- Nevertheless, local XYZ and inferred camera XYZ track the same large-scale displacement over the capture, and their separation remains within about 1.3–3.0 units. Together with all eight root sentinels and zero position failures, this is strong runtime support that Candidate-A is root/world-space position data. It is not a direct comparison against Unity `Transform.position`; retain the distinction in evidence labels.
- Camera native pointer remained stable. View dirty byte was 1 for all 24 samples; Projection dirty byte was 0 for all samples. View changed in 18 adjacent intervals while dirty; it never changed in a clean interval because no clean interval occurred. Thus the raw View cache is demonstrably dynamic, but the dirty-byte semantics and a fresh/clean state were not established.
- Projection was bitwise-stable at the reported precision across all samples.
- Several View max-element deltas were exceptionally large (e.g. 665.0408, 273.6430, 819.9127). These cannot be treated as ordinary smooth camera rotation without checking matrix snapshot coherence. A concurrent update/tearing or camera-state transition is possible; the current output does not distinguish them.

### Evidence status after this capture

- Candidate-A XYZ: **strongly supported as root/world-space position**, with a remaining direct-Unity-getter comparison gap.
- Parent index `-1): **observed for all eight sampled entities**, but its sentinel semantics are not independently proven from the parent-array implementation.
- View cache: **dynamic and updated during the capture**, but freshness/dirty-flag meaning remains unresolved.
- Do not yet label the View matrix as consistently fresh merely because its values change. A follow-up should perform repeated back-to-back reads of the complete 16-float matrix per sample, validate rotation-basis magnitudes/determinant and translation continuity, and report every raw matrix only around anomalous deltas. The next capture should keep the local player stationary and rotate only the camera, as originally prescribed.
