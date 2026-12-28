# Visual Overlay Test — Continuity Handoff

**Updated:** 2026-12-28  
**Scope:** Termux Overlay Host experiment and its relationship to the Free Fire TH spatial-analysis work.

## Objective

The intended next validation is an end-to-end visual test of the existing spatial-data pipeline, rather than another fixed-rectangle or manually supplied-coordinate demonstration. The overlay is only the display endpoint; a fixed rectangle does not validate player-data acquisition, coordinate semantics, projection, or alignment.

## Evidence already available

- The TH target is `com.dts.freefireth`, ARMv7 / ELF32.
- PlayerNetwork enumeration from `MatchGame.m_ReplicationEntitis` has already worked in the existing read-only probes.
- Candidate-A Transform record XYZ at `+0x00/+0x04/+0x08` has strong root/world-position support from the 2026-12-28 freshness capture, but it has not been directly compared with Unity's Transform.position getter.
- Native Camera View and Projection matrix locations, normalized viewport, and display dimensions have been identified.
- Manual W2S arithmetic has been exercised, but the captured inputs were explicitly uncomposed XYZ and produced mixed/inconsistent screen points. This is not a validated player-box projection.
- The standalone Termux Overlay Host can display a static green rectangle on-device.
- The C overlay client compiles, but its abstract LocalSocket connection was refused because the Android-side receiver is not implemented.
- The later Intent-based RECT/CLEAR modification only accepts manually supplied screen coordinates. It does not consume the spatial probes or track entities.

## Correct interpretation of current state

The overlay drawing smoke test passed; the end-to-end spatial visualization test has **not** been performed. Do not describe the current setup as tracking players or as a working C-to-Android bridge.

Do not repeat completed entity enumeration, Transform-offset discovery, camera-chain discovery, display-size discovery, or static rectangle rendering. Keep the Termux overlay experiment separate from the evidence ledger for the game binaries.

## Next validation boundary

Continue only in a controlled, authorized test scene where the displayed entities and their source data are under the tester's control. The validation should establish, in order:

1. A well-defined input record with known entity identity and position.
2. A defensible world-space position and camera snapshot from the same capture interval.
3. Projection validity and screen-coordinate agreement against known scene positions.
4. Box anchor/extent behavior and clipping.
5. Dynamic overlay update, clear, and lifecycle behavior.

The LocalSocket receiver remains an independent UI transport task; it must not be mistaken for the spatial validation itself. A minimal controlled-scene feed can be used to validate the renderer and transport without turning the overlay into a live opponent-tracking aid in a public match.

## Immediate resume point

Do not add more camera-discovery probes by default. First choose a controlled test source with known entities and positions, then validate the existing projection/box pipeline against that ground truth. Only after those measurements are coherent should the overlay transport be connected and evaluated.
