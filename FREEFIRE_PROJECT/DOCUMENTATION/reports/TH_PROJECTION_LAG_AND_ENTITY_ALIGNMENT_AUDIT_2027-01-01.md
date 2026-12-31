# TH Projection Lag and Entity Alignment — Deep Source Audit
Date: 2027-01-01
Branch: `feature/ffth-projection-lab-apk`
Target: `com.dts.freefireth` (ARM32 game process; ARM64 native reader)

## Scope and inspected sources
- `TEST_BLOCKS/th_live_reader_binary_probe.c` — blob `8d3c2d3d42896a62df555a056d90b00a52c99836`
- `ANDROID_PROJECTION_LAB/app/src/main/java/org/maxess/projectionlab/ProjectionOverlayService.java` — blob `03dcf75de31c693146c38c7558c314b6fe41067b`
- `PROJECT_FOOTPRINT_MEMORY_AID.md` — current branch copy.
- Existing spatial evidence in Phases 23.7, 24.7, 25–26, 21AV–21BI and the camera analysis report.

## Executive conclusion
The current result is not explained by a single bad FPS constant. Two independent defects remain in the implementation:

1. **Position semantics are not sufficiently proven.** The reader promotes the first three float words of a 0x30-byte native Transform record to world XYZ. However, the footprint's later evidence explicitly leaves the record ABI/field semantics unresolved, and the movement-correlation attempts did not produce a valid same-entity controlled moving/stationary pair. The runtime renderer therefore consumes a position candidate as if it were confirmed world position.
2. **The 30 Hz rate is only a requested ceiling, not an achieved rate.** The reader repeats expensive process discovery, module/context resolution, full dictionary enumeration, and many individual memory ioctls in every cycle. The UI status string says `~30 FPS` literally; no measured capture or draw rate is reported.

The geometry then adds further unverified assumptions: Player root is used as the lower anchor, controller center-Y is discarded, the controller is approximated as a world-axis-aligned square in X/Z, and controller orientation/component-transform relationships remain unresolved.

No runtime geometry change is justified until the position and bounds sources are validated. This audit intentionally does not patch the drawing formula by guessing.

## Finding 1 — the reader's XYZ source is still a candidate
In `get_candidate_xyz()`, the reader:
- follows Player +0x38 → managed Transform +0x08 → native Transform;
- follows native +0x1C to the hierarchy and reads index +0x20;
- reads a 0x30-byte record at matrix-base + index*0x30;
- copies record bytes +0x00, +0x04, +0x08 into `xyz[]`;
- rejects records whose parent entry is not -1;
- rechecks the native/hierarchy/index pointers.

These checks establish a stable readable pointer chain and a root-parent sample. They do **not** by themselves establish that the first three words are Unity world position.

The later project evidence is explicit:
- Phase 23.7 identifies a contradiction between the source helper's TMatrix layout and an earlier shifted raw-record interpretation; the record ABI must not be promoted without resolving the discrepancy.
- Phase 24.7 records five byte-identical snapshots while stationary, which validates address stability only.
- Subsequent stationary/moving-labelled attempts failed to establish a valid same-entity movement correlation. One paired moving/stationary record was byte-identical; the moving entity itself was not independently proven to be moving.
- The source helper's TMatrix shape is suggestive (position-like first 12 bytes, quaternion-like region around +0x10, scale-like values around +0x20 in some captures), but this is not a controlled semantic proof. A plausible layout is not sufficient.

**Impact:** if record +0/+4/+8 are not the exact world translation for the sampled native Transform, every corner is projected from the wrong 3D origin. Correct height/radius values cannot repair that error.

**Required closure:** compare the same live PlayerNetwork's record against a Unity-derived world anchor under three conditions: stationary, deliberate translation in a known direction, and camera-only rotation. Preserve object identity, PID, module base, native Transform pointer, hierarchy pointer, index, parent index, and full 0x30-byte record in every sample. Do not select the first registry object independently in each phase.

## Finding 2 — current bounds formula does not represent the complete CharacterController transform
The Java `makeEntity()` method currently constructs:
- bottom = Player Transform root Y;
- top = root Y + effective height;
- horizontal corners = root X/Z ± radius;
- four corners at each of those Y values.

It does not use the sampled center-Y, even though the native reader sends it. It also ignores the controller's orientation and the component Transform relationship.

This is not yet a validated CharacterController world AABB:
- Unity documents `CharacterController.center` as relative to the component Transform's position, not automatically relative to the inherited Player cached Transform. The component Transform may have a different origin.
- The prior native disassembly proves a Player controller-top accessor in the Legacy path, but does not prove that Player root is the lower capsule endpoint.
- `Component.get_transform()` at the known wrapper RVA remains unresolved; therefore CharacterController Transform versus Player +0x38 is not compared.
- `upDirection` has not been resolved in the live sample. PhysicalCCT is skipped by the current reader.
- A world-axis-aligned square from radius is only an envelope approximation; it is not an oriented capsule or the character mesh.

Unity's API documentation describes `Collider.bounds` as a world-space bounding volume, and CharacterController inherits Collider. That makes the native-backed `Collider.get_bounds_Injected` path a stronger candidate for the actual controller AABB than manually reconstructing bounds from an unverified origin. It still needs exact TH binary/runtime validation. For a visual silhouette, `Renderer.bounds` is another world-space AABB candidate, but the correct player SkinnedMeshRenderer(s) must first be identified.

## Finding 3 — the "30 FPS" implementation does not measure 30 FPS
The native loop calls `pace_30fps()` at the start of each cycle. This establishes a minimum start-to-start interval target of about 33.33 ms only when processing is faster than the deadline. It cannot make a slow iteration complete within 33 ms.

Each loop currently:
1. runs `ps -A -o PID,NAME` through `popen()` to rediscover the target PID;
2. opens the driver;
3. resolves both module bases again;
4. re-resolves GameFacade/MatchGame/dictionary;
5. scans the full dictionary array;
6. resolves class names using `read_string()`, which issues one memory ioctl per character;
7. rereads avatar/team flags for each PlayerNetwork;
8. reads controller and Transform pointer chains per accepted entity;
9. samples camera and display state;
10. closes the driver.

The current dictionary length in the recent runtime context is around 89. Even with that modest length, per-entry hash/object/class/name reads plus byte-at-a-time class-name reads can produce hundreds of ioctl calls in one cycle. The exact count and duration have not yet been measured; do not present a numeric achieved FPS.

The Java status string appends `~30 FPS` as fixed text. It is not calculated from timestamps. Therefore the displayed label cannot be used as evidence of actual capture rate.

**Performance work required:**
- instrument per-stage elapsed nanoseconds and memory-ioctl count before optimizing;
- cache PID/module bases/driver handle for the lifetime of the process, revalidate on PID change;
- refresh dictionary membership at a lower cadence, while validating cached entity pointers every capture;
- bulk-read the dictionary entry array in one operation where the existing driver ABI allows it;
- replace byte-at-a-time class-name reads with bounded block reads and cache class-name resolution by class pointer;
- batch adjacent fields and avoid repeating stable pointer-chain work;
- report measured capture Hz, median/p95 capture duration, and rendered Hz separately.

Do not invent a new batch ioctl or alter the kernel driver ABI without inspecting the driver's implementation.

## Finding 4 — sequential entity and camera sampling is not an atomic frame
Entities are sampled sequentially and the camera matrices are captured only after entity enumeration. If enumeration takes a substantial fraction of a frame, the first entity position and the camera matrix represent different moments. Moving targets and camera rotation then produce visible spatial lag/misalignment even when each individual read is valid.

After instrumentation, capture camera matrices at the start and end of the entity sample. Compare the two camera samples and record per-entity sampling timestamps. If the camera changed materially during the entity pass, either shorten the pass, reject the mixed-time frame, or use a controlled interpolation strategy only after its correctness is demonstrated.

## Finding 5 — UI delivery can queue stale snapshots
The reader thread calls `mainHandler.post()` for every complete frame. The UI runnable then stores the snapshot and calls `postInvalidate()`. If the main thread falls behind, posted frame runnables can accumulate and render old snapshots after newer ones have already been acquired.

Use a latest-frame mailbox (single replaceable snapshot) with at most one pending UI callback. Schedule drawing with `postInvalidateOnAnimation()` / Choreographer so presentation is aligned to display vsync. Measure capture Hz and draw Hz separately. Android's documentation explicitly describes Choreographer as the display-frame timing mechanism and warns that slow View rendering causes dropped frames/jank.

## Finding 6 — projection math is plausible, but still needs an end-to-end anchor check
The Java multiply routine indexes matrices as column-major and computes `projection * (view * worldPoint)`. Unity documents Matrix4x4 as column-major, with translation in the last column. Unity's Camera documentation defines WorldToScreenPoint in pixel coordinates with a bottom-left origin; the code's Y inversion is consistent with Android Canvas's top-left origin.

This makes the basic multiplication convention plausible; it does not prove that the exact native slots currently read are the same CPU-side View/Projection matrices consumed by this build's `WorldToScreenPoint_Injected` path, or that the overlay and game use identical pixel rectangles.

One concrete geometric edge case remains: `projectBounds()` rejects an entire entity if any one of its eight corners has clip-W <= 0. It does not clip box edges against the camera near plane. An entity intersecting the near plane can therefore disappear abruptly or produce unstable extents. This is secondary to the unproven world position.

## Highest-value next sequence
1. **Position/anchor diagnostic first:** for every PlayerNetwork in one live snapshot, emit identity/local/team flags, Player +0xB70 cached List<Vector3> pointer/size/items, Player +0x4DC head node, Player +0x4E0 hip node, Player +0x388 legacy controller, controller native pointer, Player +0x1C0 mode, full Transform record, parent index, and camera matrices. Read only; do not label raw record fields as XYZ. The cached bounding list is known from native disassembly to update two anchors when invoked: index 0 = controller-top and index 1 = head world position. Its runtime population/freshness must be checked before use.
2. **Resolve component origin:** resolve `Component.get_transform()` and compare CharacterController's own Transform with Player +0x38. Then resolve `Collider.bounds`/native bounds getter as a candidate world AABB.
3. **Performance instrumentation:** add counters/timestamps to the live reader and UI. Establish actual capture Hz, per-stage p50/p95, ioctl count, and rendered Hz. Then optimize the hot path using cached stable state and bulk reads.
4. **Projection calibration:** once a genuine world anchor is available, compare its manually projected pixel coordinates against the game's `Camera.WorldToScreenPoint` path or a native/game-generated reference point. Only after a point matches should box extents be tuned.
5. **Bounds construction:** prefer a validated world-space collider/renderer AABB or a verified controller component transform/up-direction. Do not continue adjusting arbitrary height offsets.

## Current decision
Do not increase the nominal frame target or tune radius/height offsets yet. The immediate blockers are unverified per-entity world position and a high-cost per-frame discovery path. The next code change should be a read-only diagnostic plus timing instrumentation, not another guessed geometry formula.

## External technical references
- Unity Matrix4x4 (column-major): https://docs.unity.com/en-us/engine/6000.0/script-reference/unityengine/matrix4x4
- Unity Camera.WorldToScreenPoint (screen pixel coordinates): https://docs.unity.com/en-us/engine/6000.0/script-reference/unityengine/camera/worldtoscreenpoint
- Unity Transform.localPosition and parent transforms: https://docs.unity.com/en-us/engine/6000.5/script-reference/unityengine/transform/localposition
- Unity CharacterController.center relative to Transform position: https://docs.unity.com/en-us/engine/6000.6/script-reference/unityengine/charactercontroller
- Unity Collider.bounds world-space volume: https://docs.unity.com/en-us/engine/6000.6/script-reference/unityengine/collider/bounds
- Android Choreographer frame callbacks: https://developer.android.com/reference/android/view/Choreographer.FrameCallback
- Android slow rendering/jank: https://developer.android.com/topic/performance/issues/render
