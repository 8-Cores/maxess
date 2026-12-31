# TH Entity Bounds Alignment — Native Binary Investigation

Date: 2027-01-01  
Target: `com.dts.freefireth`, ARM32 / ELF32  
Binary identity: `libil2cpp.so` Build ID `6cc3f7107c35930334b4337ea37bb0760d1dfb37`; `libunity.so` Build ID `16b9c376b85a7dc0`.

## Executive finding

The previous APK used:

```text
centerWorldY = rootY + CharacterController.center.y
bottom       = centerWorldY - height/2
top          = centerWorldY + height/2
```

That construction did not follow the game's own `Player.GetCharacterControllerTopPosition()` implementation in the currently observed Legacy CharacterController mode. The native method constructs its top anchor from the Player Transform world position plus the effective controller height. The two formulas differ in the user's standing and prone samples by exactly 0.08 world units:

| State | Height | Center Y | centerY - height/2 | Native top offset |
|---|---:|---:|---:|---:|
| Standing | 1.34 | 0.75 | 0.08 | 1.34 |
| Prone | 0.90 | 0.53 | 0.08 | 0.90 |

The old envelope was therefore shifted upward by 0.08 units relative to the game's own top anchor. The live overlay now uses the native top-anchor convention for the observed Legacy path: top = root + effective height. The implementation currently uses root as the provisional lower anchor; the native method directly proves the top point, not the bottom point.

## 1. Native method disassembly

Method: `Player.GetCharacterControllerTopPosition()`  
RVA: `0x0684BE0C` (ARM32 ARM mode).

### 1.1 Mode branches

- The method first calls `Player.get_IsFootball()` at RVA `0x067943D8`. If true, it takes a separate football-specific path that obtains a football-related vector/radius. That branch is not the ordinary character-controller envelope and is not implemented by this reader.
- In the non-football path, it checks `Player+0x1C0` (`UsePhysicalCharacterController`).
- The currently observed runtime survey reported `UsePhysicalCharacterController=0` for all 15 sampled PlayerNetwork records. The APK reader is intentionally limited to this Legacy mode.
- The PhysicalCCT branch is separate and uses the component's CharacterUp/Height data path. It remains excluded until its runtime orientation/center semantics are integrated.

### 1.2 Legacy CharacterController path

Relevant instruction/data flow in `0x0684BE0C`:

1. The method calls `Entity.get_Position()` at RVA `0x08101858`, returning the Player Transform world position into a local Vector3 buffer.
2. It checks `Player+0xB10` (height override active).
3. If active, it loads effective height from `Player+0xB14`.
4. Otherwise, it follows the legacy CharacterController reference at `Player+0x388` and obtains the controller height through the native-backed getter path.
5. It adds that effective height to the Y component of the Player world position and returns the resulting Vector3.

The ordinary Legacy result is therefore:

```text
Top.x = PlayerWorldPosition.x
Top.y = PlayerWorldPosition.y + EffectiveCharacterHeight
Top.z = PlayerWorldPosition.z
```

This is direct ARM32 instruction/data-flow evidence, not a geometric guess. It also confirms that the Player height override must be respected when constructing the top anchor.

### 1.3 Why CharacterController.center is not the vertical anchor here

The separate `UnityEngine.CharacterController.get_center_Injected` native implementation in `libunity.so` (RVA `0x001FADE4`) copies the native CharacterController object's +0x6C/+0x70/+0x74 Vector3 to the output. This confirms the source of the local center property. However, the Legacy branch of `GetCharacterControllerTopPosition()` does not use that center value; it uses Player world position + effective height.

Therefore `centerY ± height/2` is not the game's own top-anchor convention for this path. Center X/Z can still matter for horizontal placement; because the record's rotation semantics are not yet fully verified, the reader skips entities whose local center X or Z exceeds 0.05 rather than applying an unverified rotation.

## 2. Transform position and parent semantics

- `Player+0x38` → managed Transform → cached native Transform.
- Candidate-A native hierarchy pointer: native Transform +0x1C.
- Candidate-A transform index: native Transform +0x20.
- Matrix-record base: hierarchy +0x18; parent-index base: hierarchy +0x1C.
- Record stride: 0x30; position components at record +0x00/+0x04/+0x08.
- Phase 21.13 established high-confidence world-position semantics through controlled same-entity movement and the independent native `Entity.get_Position → Transform.get_position_Injected` path.
- Parent index -1 was observed for all 15 PlayerNetwork objects in one runtime snapshot and all 8 in the world-position/camera capture. The APK reader now requires parent=-1 and skips non-root transforms instead of silently using a local position as world-space.

The +0x10..+0x1C record words have quaternion-like values in several samples. Their exact field order and world/local orientation semantics remain unproven, so the renderer does not consume them.

## 3. Camera/entity temporal coherence

The previous live reader captured camera matrices before enumerating and sampling entities. That widened the time interval between the camera pose and the entity positions.

The reader now:
- samples controller data as one contiguous 0x14-byte block (height, radius, center);
- rechecks the native CharacterController pointer after that read;
- reads the full 0x30-byte Transform record in one operation;
- rechecks the Transform native pointer, hierarchy pointer, and index;
- requires the observed root-parent sentinel (-1);
- captures the adjacent View+Projection 0x80-byte block after entity sampling, in one read;
- validates the View 3×3 basis for near-unit axes, near-orthogonal axes, and determinant magnitude near one.

The camera View dirty byte was 1 in every sample of the previous 24-sample capture while the matrix changed in 18 intervals. The byte is therefore not used as a simple stale/fresh gate. The new structural check does not invoke Unity's getter or refresh path; it rejects malformed/torn-looking matrices only.

## 4. Implementation status

Updated:
- `TEST_BLOCKS/th_live_reader_binary_probe.c`: restored the missing Candidate-A read helper, batched controller/Transform reads, added pointer revalidation, root-parent gating, and camera matrix structural validation.
- `ANDROID_PROJECTION_LAB/app/src/main/java/org/maxess/projectionlab/ProjectionOverlayService.java`: uses bottom=root and top=root+height for the Legacy CCT envelope; rejects lateral center offsets pending verified rotation.
- APK version bumped to 0.7.0.

The C reader correction commit `d19ce4abfe4548674cb62bf0c0343d37455f1e6e` passed GitHub Actions build and APK verification (run `53053607701`). The root-anchor Java change commit `7edc1e0daccde85fbd619d0771f362863ac80202` also passed build and APK verification (run `53053814437`). The subsequent version bump and documentation commits have their own CI runs; consult the branch's latest run before distributing the final artifact.

## 5. Remaining limitations

- Runtime visual alignment has not yet been validated after the top-anchor correction. The lower endpoint is still provisional.
- The implementation assumes the normal non-football Legacy CCT path. Football-specific and PhysicalCCT branches are skipped/not integrated.
- The native CharacterController upDirection getter cache was unresolved in the supplied runtime sample. World-up is not universally proven.
- dump.cs identifies UnityEngine.Component.get_transform() at RVA 0x9D72740. Its native internal-call path has not yet been resolved, so the CharacterController component's own Transform cannot yet be assumed identical to Player+0x38.
- Transform rotation candidate fields are not used.
- This is a controller-derived projected envelope, not a skinned-mesh silhouette.
- The matrix basis filter improves structural coherence but does not refresh the native View cache or guarantee atomicity with the game's render frame.


---

## Addendum — 2027-01-01: INVALID_CAMERA_FRAME, cadence, and pause handling

The live reader contained an ordering defect: it validated the View/Projection/viewport arrays and display dimensions before calling `resolve_camera()`. These stack values were not initialized at that point, so the reader could reject a frame before acquiring camera data. That premature validation was removed; camera validation now runs only after the camera acquisition routine succeeds.

The strict orthonormal View-basis test was also relaxed to a degeneracy test. All matrix elements must remain finite, and the three basis vectors must have nonzero plausible magnitudes with a nondegenerate determinant. The new limits tolerate modest scale/skew; they are deliberately not presented as a final proof of camera correctness without a live sample.

Acquisition now uses monotonic absolute-deadline pacing at 33,333,333 ns start-to-start (approximately 30 Hz). This includes processing time in the cadence and avoids adding a fixed 33 ms delay after each completed frame.

For pause handling, the root reader checks Android's resumed/focused Activity records through `dumpsys activity activities` at 2 Hz. If the target package is not the resumed/focused Activity, it emits `GAME PAUSED` and stops sampling. The Java overlay View becomes invisible until a new live frame arrives. This is a foreground-state approximation, not a direct callback from Free Fire; OEM dumpsys formatting and multi-window behavior still need device validation. If dumpsys state cannot be identified, the reader fails open rather than permanently suppressing output.

APK metadata is now 0.8.0 / versionCode 8. No on-device result is claimed at this stage.
