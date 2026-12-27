# TH Camera — Deep Static Binary Analysis
**Date:** 2026-12-27  
**Target:** com.dts.freefireth, ARMv7 / ELF32  
**Scope:** dump.cs, libil2cpp.so, libunity.so, global-metadata.dat and project file inventory. Static analysis only; no runtime camera probe was run.

## 1. Executive result

This pass resolves the managed-to-native camera-object chain and the managed camera API contract. It does **not** resolve the native C++ Camera object's internal matrix-storage offsets.

The confirmed ordinary (unpatched fallback) route is:

`MatchGame + 0x78` → CameraControllerManager → `get_GameCamera()` fallback reads manager `+0x10` → managed UnityEngine.Camera → inherited UnityEngine.Object `m_CachedPtr` at managed Camera `+0x08` → native Unity Camera object.

The decisive new evidence is the body of UnityEngine.Object.GetCachedPtr at libil2cpp RVA 0x9D79108:
`ldr r0, [r0, #0x8]`
`bx lr`
This is direct native confirmation of the managed cached-pointer field, not a convention inferred from another Unity build.

The Camera matrix properties are engine-backed internal calls. Their IL2CPP wrappers allocate output buffers (64 bytes for Matrix4x4; 16 bytes for Rect), resolve a native function pointer, invoke it, and copy the return data. They do not load a matrix from a fixed offset in the managed Camera object.

## 2. Artifact identity

- libunity.so: 15,663,012 bytes; ELF32 little-endian ARM EABI5; Build ID 16b9c376b85a7dc0; SHA-256 651454bd710a555371cbb17bb3e9b2173ce7ca45f36f87a669c12551094fa321.
- libil2cpp.so: 173,727,088 bytes; ELF32 ARM EABI5; Build ID 6cc3f7107c35930334b4337ea37bb0760d1dfb37.
- dump.cs: 69,504,587 bytes; SHA-256 65bd410833b6abb9a003855dac45000d651cbd03b2ca89144e233c4a9977e399.
- .note.unity in libunity.so explicitly records Unity Technologies version 2018.4.12f1_0. This establishes the engine version of this library only. It does not independently establish the Free Fire APK release or OB number.

## 3. MatchGame and camera-manager path

### 3.1 MatchGame → manager

dump.cs declares MatchGame.m_CameraControllerManager at object offset +0x78. GetCameraControllerManager is RVA 0x6BCAB84.

Native fallback disassembly:
- 0x6BCABD0: ldr r0, [r4, #0x78]
- 0x6BCABD4: pop {r4, r5, r11, pc}

The method begins with an IL2CPP/IFix patch-dispatch preamble. If the patch check takes the no-patch branch, the field load above is executed. If a runtime patch is active, the alternate dispatch path may override the getter. Therefore +0x78 is statically confirmed as the normal fallback field access, not a guarantee about every patched runtime invocation.

### 3.2 manager → GameCamera

dump.cs TypeDefIndex 34338 declares:
- Camera field HAOKEMHFCMJ at +0x10
- Camera field KDKLNFCKKMI at +0x14
- CameraControllerBase[] at +0x20

get_GameCamera is RVA 0x6AD9838. Its no-patch fallback at 0x6AD9884 executes:
- ldr r0, [r4, #0x10]
- pop {r4, r5, r11, pc}

This ties the getter's ordinary return path to the Camera-typed field at manager +0x10. The +0x14 Camera field remains a separate, semantically unclassified field; it is not needed for the ordinary GameCamera fallback chain.

The same patch-dispatch qualification applies: an active runtime method patch could replace the fallback result.

## 4. Managed Camera → native Camera

dump.cs inheritance chain:
- Camera : Behaviour
- Behaviour : Component
- Component : Object
- Object declares private IntPtr m_CachedPtr at +0x08.

Object.GetCachedPtr is RVA 0x9D79108. The ARM32 body is exactly:
- 0x9D79108: ldr r0, [r0, #0x8]
- 0x9D7910C: bx lr

This proves that the Unity managed object's native cached pointer is read from managed object offset +0x08. Because Camera inherits Object through Behaviour and Component, the same inherited field position applies to a managed Camera instance.

**Resolved:** managed GameCamera object → native Unity Camera pointer at managed Camera +0x08.

**Not implied:** the native C++ Camera object's C++ member offsets. The cached pointer identifies the native object; it does not disclose that object's internal layout.

## 5. Camera class layout and why matrix offsets are not managed fields

dump.cs Camera (TypeDefIndex 42338) extends Behaviour. Its listed fields are static callback delegates; it declares no instance Matrix4x4 fields for view or projection. Its public matrix properties are methods, not instance data members.

The inherited m_CachedPtr is the one managed-side link into the native object. Therefore, looking for a managed Camera+constant matrix offset is the wrong model for this build.

This does not prove that the native C++ Camera has no cached matrix members. It proves only that the IL2CPP-managed Camera wrapper does not declare them and that the public getters go through native calls.

## 6. Internal-call API contract proved from the TH binaries

dump.cs and libil2cpp.so agree on the following methods:

| API | Managed wrapper RVA | Injected/native-call wrapper RVA | Result |
|---|---:|---:|---|
| get_worldToCameraMatrix | 0x9D1E318 | 0x9D1E3B4 | Matrix4x4, 64 bytes |
| get_projectionMatrix | 0x9D1E518 | 0x9D1E5B4 | Matrix4x4, 64 bytes |
| get_pixelRect | 0x9D1DF9C | 0x9D1E00C | Rect, 16 bytes |
| WorldToScreenPoint | 0x9D1E764 | 0x9D1E7FC | Vector3, 12 bytes |
| WorldToViewportPoint | 0x9D1E860 | 0x9D1E8F8 | Vector3, 12 bytes |

The Camera-related method signatures are present as strings in libil2cpp.so:
- UnityEngine.Camera::get_worldToCameraMatrix_Injected(UnityEngine.Matrix4x4&)
- UnityEngine.Camera::get_projectionMatrix_Injected(UnityEngine.Matrix4x4&)
- UnityEngine.Camera::get_pixelRect_Injected(UnityEngine.Rect&)
- UnityEngine.Camera::WorldToScreenPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera/MonoOrStereoscopicEye,UnityEngine.Vector3&)
- UnityEngine.Camera::WorldToViewportPoint_Injected(UnityEngine.Vector3&,UnityEngine.Camera/MonoOrStereoscopicEye,UnityEngine.Vector3&)

Disassembly of the matrix getter wrappers shows:
1. A 64-byte stack output buffer is allocated and zero-initialized.
2. A signature string is passed to the internal-call resolver helper at RVA 0x9F23E70.
3. The resolved function pointer is cached.
4. The pointer is invoked with the managed Camera instance and output buffer.
5. The 64-byte result is copied to the managed Matrix4x4 return buffer.

The WorldToScreenPoint and WorldToViewportPoint wrappers likewise resolve and call native function pointers. Their injected interfaces use a Camera instance, input Vector3 reference, eye selector, and output Vector3 reference.

The matching internal-call names also occur in libunity.so's .rodata. This establishes that the engine-side binding names exist. The native implementation addresses and native object member offsets were not recovered in this pass.

## 7. Matrix and Rect data layout

dump.cs declares Matrix4x4 as 16 floats in 64 bytes:
- m00 at +0x00, m10 +0x04, m20 +0x08, m30 +0x0C
- m01 at +0x10, m11 +0x14, m21 +0x18, m31 +0x1C
- m02 at +0x20, m12 +0x24, m22 +0x28, m32 +0x2C
- m03 at +0x30, m13 +0x34, m23 +0x38, m33 +0x3C

The dump annotates these as NativeName m_Data[0] through m_Data[15]. The 16-byte Rect output is:
- x at +0x00
- y at +0x04
- width at +0x08
- height at +0x0C

These are layouts of the **getter output structures**. They are not offsets inside the native Camera object.

## 8. Projection route: a stronger alternative to guessing matrix offsets

The engine API gives two possible exact-projection interfaces:
- Camera.WorldToScreenPoint(worldPosition)
- Camera.WorldToViewportPoint(worldPosition)

WorldToScreenPoint returns pixel-space coordinates; Unity documents the screen origin at lower-left and its z component as distance from the camera. WorldToViewportPoint returns coordinates normalized relative to the camera viewport, with bottom-left (0,0), top-right (1,1), and z as distance from the camera.

Therefore, if an in-process call path is available, the engine itself can provide reference projected coordinates without reverse-engineering matrix storage. The getter APIs can also return the exact 64-byte view and projection matrices.

For the current external read-only memory-reader architecture, these managed calls cannot simply be invoked by reading memory. If the implementation remains strictly out-of-process/read-only, it still needs either:
1. the native Camera matrix storage location, once resolved; or
2. a separately justified in-process call mechanism.

Do not conflate the availability of an API with the ability of an external reader to execute it.

## 9. Deep inspection of libunity.so and the remaining boundary

libunity.so is stripped:
- no .symtab section;
- no .debug_info/.debug_line sections;
- only 420 .dynsym entries;
- no dynamically exported symbol names matching Camera, projection, WorldToScreenPoint, or pixelRect;
- .ARM.exidx retains unwind/function-start metadata, but not the missing C++ names or member layout.

The binary contains camera binding strings, including:
- UnityEngine.Camera::get_projectionMatrix_Injected at file offset 0xABA06
- UnityEngine.Camera::get_worldToCameraMatrix_Injected at 0xD397A
- UnityEngine.Camera::WorldToScreenPoint_Injected at 0x1196BE
- UnityEngine.Camera::WorldToViewportPoint_Injected at 0x125492
- UnityEngine.Camera::get_pixelRect_Injected at 0x136A94

A bounded cross-reference pass checked direct absolute-pointer occurrences, relocation addends, ARM PC-relative literal-load/add patterns, and immediate MOVW/MOVT/PC-relative address construction for these exact binding-name locations. It did not recover a direct code/data reference that identifies the corresponding native C++ handler. This is a negative result for the searched reference forms, not proof that no indirect registration or computed lookup exists.

### 9.1 Critical debug-symbol lead

The ELF has a .gnu_debuglink section naming exactly:
- libunity.sym.so

The associated CRC bytes are 37 E0 89 19, interpreted little-endian as 0x1989E037. The library Build ID is 16b9c376b85a7dc0.

The exact matching public-symbol file is therefore the next high-value static artifact. A random libunity.sym.so from another Unity version, ABI, backend, or build configuration must not be trusted. Verify the candidate by Build ID and the debuglink CRC before using its symbol names.

The expected Unity installation location for the IL2CPP ARMv7 public symbols in the matching editor distribution is:
Editor/Data/PlaybackEngines/AndroidPlayer/Variations/il2cpp/Release/Symbols/armeabi-v7a/libunity.sym.so

If engine code stripping was enabled in the original app build, the game's symbols package may instead contain libunity.sym.so. The project Library inventory currently contains neither libunity.sym.so nor an accompanying symbols.zip.

Unity's Android symbol documentation explains that public symbol files provide function-name resolution, while a separate debug-information file would be needed for richer source/debug metadata. Unity community guidance for older editor versions also points to the Editor installation's AndroidPlayer/Variations/.../Symbols path. Use exact identity checks; do not accept a same-version label by itself.

## 10. Free Fire MAX comparison — strictly separate

The historical MAX ARM64 investigation found its own chain and matrix positions:
- NativeCamera +0x80: View
- NativeCamera +0xC0: Projection
- NativeCamera +0x100: ViewProjection

Those were supported by MAX runtime captures and VP≈P×V validation. They remain MAX-only observations. The TH chain now established is a managed Camera object whose inherited native pointer is at managed +0x08. There is no evidence tying TH's native Camera layout to MAX's NativeCamera layout. Do not test or use MAX +0x80/+0xC0/+0x100 in TH.

## 11. Final evidence ledger

| Question | Status | Evidence |
|---|---|---|
| Engine version of this libunity | Confirmed | .note.unity = 2018.4.12f1_0 |
| MatchGame camera manager fallback field | Confirmed | getter fallback loads this+0x78 |
| GameCamera fallback field | Confirmed | getter fallback loads manager+0x10 |
| Camera field is UnityEngine.Camera | Confirmed | dump field type |
| Camera managed cached native pointer | Confirmed | inherited Object.m_CachedPtr+0x08 and GetCachedPtr load |
| Native Camera pointer chain | Confirmed for no-patch fallback | combined dump + disassembly |
| Camera view/projection getter APIs | Confirmed | dump + native wrappers + binding signatures |
| PixelRect getter API | Confirmed | dump + native wrapper |
| W2S / Viewport projection APIs | Confirmed | dump + native wrappers + signatures |
| Matrix4x4 / Rect output layouts | Confirmed | dump structure declarations |
| Native C++ Camera member offsets for View/Projection/VP | Unresolved | stripped libunity; no matched symbols/handler mapping |
| Runtime patch state for the two game getters | Unresolved | static dispatch preamble, no runtime observation |
| TH matrix freshness/ordering and P×V numerical parity | Unresolved | no TH runtime matrix capture |

## 12. Recommended continuation

Do not write another generic matrix-offset scan and do not reuse MAX offsets. The shortest useful next step is to acquire the matching libunity.sym.so or symbols.zip, verify Build ID and debuglink CRC, then resolve the Camera internal-call handler names/addresses against libunity.so. That may expose the native handler entrypoints and narrow the C++ Camera data path.

If the symbol file still does not expose the relevant static/native implementation, the remaining proof requires either a carefully bounded runtime observation of the native Camera pointer and candidate matrix data, or a controlled in-process call to the existing Unity getter/API. The runtime branch should compare returned matrices / projected points against the same camera and same frame; do not infer offsets from plausible-looking floats alone.

No new runtime probe was run and no TH matrix-storage offset is being asserted in this report.

## 13. Exact symbol-source acquisition and validation (2026-12-27)

### 13.1 Official Unity build identity

The official Unity 2018.4.12f1 release page records:
- Release date: 2019-10-28.
- Changeset: `59ddc4c59b4f`.
- Official Unity Hub locator: `unityhub://2018.4.12f1/59ddc4c59b4f`.

The corresponding official Windows Android Build Support installer URL is:
`https://download.unity3d.com/download_unity/59ddc4c59b4f/TargetSupportInstaller/UnitySetup-Android-Support-for-Editor-2018.4.12f1.exe`

The expected installed public-symbol path for a non-engine-stripped IL2CPP Release ARMv7 build is:
`Editor\\Data\\PlaybackEngines\\AndroidPlayer\\Variations\\il2cpp\\Release\\Symbols\\armeabi-v7a\\libunity.sym.so`

The release page and official package URL establish an exact candidate source; they do not by themselves prove the candidate file's identity. The file must still pass the local checks below.

### 13.2 Critical condition: Strip Engine Code

Unity 2018.4 defines Strip Engine Code as an IL2CPP-only setting that removes unused engine modules/classes. Unity's Android Logcat symbol-path guidance distinguishes the source of libunity symbols:
- If Strip Engine Code is disabled, use the matching IL2CPP / Release / ABI symbol file from the Unity installation.
- If Strip Engine Code is enabled, use the libunity symbol file from the game's generated `*.symbols.zip`, not the generic editor-installation symbol file.

The target app's build setting is not available in the present artifact set. Do not infer it from APK size or from the existence of .gnu_debuglink. Therefore the installed editor file is a candidate, not an assumed match.

### 13.3 Required local validation

Current target libunity.so:
- Build ID: `16b9c376b85a7dc0`.
- .gnu_debuglink filename: `libunity.sym.so`.
- .gnu_debuglink CRC bytes: `37 E0 89 19`.
- Expected GNU debuglink CRC32 integer: `0x1989E037`.

A candidate symbol file is accepted only if:
1. Its GNU Build ID is exactly `16b9c376b85a7dc0`.
2. Its GNU debuglink CRC32 is exactly `0x1989E037`.
3. It is the ARM32/armeabi-v7a, IL2CPP, Release symbol variant.

Filename, Unity version label, or a plausible addr2line output alone is insufficient. If the editor-installation candidate fails either identity check, stop using it and seek the game's build-generated symbols.zip. Do not force symbolication against a mismatched file.

### 13.4 Current acquisition limitation

The official release page and exact installer URL were verified, but the binary installer/symbol payload was not downloaded into the analysis container during this pass. No matching `libunity.sym.so` is currently present in the project Library. Consequently, no CameraScripting handler name or native matrix offset is newly claimed.

### 13.5 Unity C# reference source cross-check

The public UnityCsReference branch `2018.4` README identifies its source snapshot as Unity 2018.4.36f1, a later patch within the same LTS line. Its `Runtime/Export/Camera.bindings.cs` declares Camera as a native-backed Unity component and lists native header dependencies including `Runtime/Camera/Camera.h` and `Runtime/Camera/RenderManager.h`. It exposes view/projection and world/screen APIs as extern native-backed members, but it does not publish the corresponding C++ class definitions or memory member offsets.

This is contextual corroboration only. Because the public branch is 2018.4.36f1 rather than the target library's exact 2018.4.12f1, do not use it to assert exact native handler identities or layouts.

Reference:
`https://github.com/Unity-Technologies/UnityCsReference/blob/2018.4/Runtime/Export/Camera.bindings.cs`

### 13.6 Static cross-reference recheck

The current libunity ELF section map includes:
- `.rodata`: VA/file offset `0x0009A040`, size `0x0010AD0D`.
- `.text`: VA/file offset `0x001B3010`, size `0x00CFEB08`.
- `.rel.dyn`: file offset `0x000044A4`, size `0x0003EF50`.
- `.gnu_debuglink`: file offset `0x00EEFB08`, size `0x14`.

Relevant Camera Internal Call strings are at:
- Projection matrix: file offset/VA `0xABA06`.
- World-to-camera matrix: `0xD397A`.
- WorldToScreenPoint: `0x1196BE`.
- WorldToViewportPoint: `0x125492`.
- pixelRect: `0x136A94`.

A direct exact-target search of .rel.dyn did not identify relocation entries to these string VAs. This supports the earlier conclusion that the registration link is not a simple direct pointer relocation in this image; it does not exclude indirect registration, hashed lookup, generated registration tables, or computed references.

## 14. Updated stopping point

The static route now has a precisely specified next artifact. The unresolved boundary is no longer “find some Unity symbols”; it is “obtain the exact ARM32 IL2CPP Release libunity symbol file that matches Build ID 16b9c376b85a7dc0 and debuglink CRC 0x1989E037.”

Once that exact file is available, resolve the Camera Internal Call handler symbols, map their ARM addresses to the stripped libunity image, and inspect their references to native Camera/RenderManager state. If the symbol file cannot be obtained, do not fabricate native Camera offsets; retain the existing getter/API path and use a bounded runtime validation only as the next evidence source.


## 15. Native Camera matrix storage recovered from libunity helper paths (2026-12-27)

This section narrows the native-layout boundary left open in §§9–14. It establishes two 64-byte matrix slots inside the native Unity Camera object. It does not identify a separate ViewProjection (VP) slot.

### 15.1 Native getter-shaped entrypoints

The exact libunity.so inspected here remains the artifact with Build ID `16b9c376b85a7dc0` and SHA-256 `651454bd710a555371cbb17bb3e9b2173ce7ca45f36f87a669c12551094fa321`.

Thumb-mode disassembly identified two two-argument, 64-byte-output entrypoints:

- Code at VA `0x001B9F80` (Thumb function pointer form `0x001B9F81`) receives the native Camera in r0 and an output Matrix4x4 buffer in r1. Its successful path calls ARM-state helper `0x0072FB30` and copies 64 bytes from the returned pointer to the output buffer.
- Code at VA `0x001BA0CC` (Thumb function pointer form `0x001BA0CD`) has the same Camera/output-buffer shape. Its successful path calls ARM-state helper `0x0072FBAC` and copies 64 bytes to the output buffer.

The two entrypoints match the signatures and output size of the TH Camera injected Matrix4x4 getters declared in dump.cs and wrapped by libil2cpp.so. The native name-to-handler registration table itself was not independently decoded from the stripped libunity image. Therefore, the object slots and update flags below are direct disassembly findings; assigning the first getter to world-to-camera/View and the second to projection is a strong semantic mapping from the getter signatures, call order, and helper behavior, but should retain that registration-table qualification until runtime correlation or exact symbols independently confirms the labels.

### 15.2 Native Camera slot A — View / world-to-camera path

The helper at ARM VA `0x0072FB30`:

- reads a byte from `[Camera + 0x49E]`;
- when the byte is nonzero, enters the matrix-refresh path using the address `Camera + 0x60`;
- returns `Camera + 0x60` on both the refreshed and non-refreshed paths.

The calling getter-shaped entrypoint copies 64 bytes from this returned address. This establishes a 64-byte matrix slot at native Camera object offset `+0x60`, associated with the world-to-camera/View getter path.

### 15.3 Native Camera slot B — Projection path

The helper at ARM VA `0x0072FBAC`:

- reads a byte from `[Camera + 0x49C]`;
- uses projection-related camera state, including the mode at `+0x4A0`, and branches through projection recomputation paths when the flag is nonzero;
- clears the byte at `+0x49C` after its refresh path;
- returns `Camera + 0xA0`.

The calling getter-shaped entrypoint copies 64 bytes from this returned address. This establishes a second 64-byte matrix slot at native Camera object offset `+0xA0`, associated with the projection getter path.

### 15.4 Result and qualification

| Native Camera offset | Size | Associated update byte | Semantic association |
|---|---:|---:|---|
| `+0x60` | 64 bytes | `+0x49E` | View / world-to-camera — strong mapping |
| `+0xA0` | 64 bytes | `+0x49C` | Projection — strong mapping |

These offsets are relative to the native pointer obtained from the managed Camera's inherited `m_CachedPtr` at managed Camera `+0x08`. They are not managed-object offsets and are unrelated to the old Free Fire MAX ARM64 values `+0x80/+0xC0/+0x100`.

The update bytes are read-only indicators. An external memory read does not invoke Unity's getter or its lazy refresh path. If a flag is nonzero, the data visible at that instant may not yet reflect the getter's refreshed result. The probe records both flag values and does not change them.

The Matrix4x4 data is 16 float32 values / 64 bytes in Unity's declared storage order: `m00,m10,m20,m30,m01,...,m33`.

No TH ViewProjection storage offset has been found. The identity of the native registration records and runtime freshness/ordering still remain separate verification points.

### 15.5 Read-only snapshot probe

Added:

`FREEFIRE_PROJECT/TEST_BLOCKS/camera_matrix_snapshot_probe.c`

The probe resolves the existing TH camera chain, then records eight samples at 250 ms intervals. For each sample it logs:

- manager, managed Camera, and native Camera pointers;
- the two update-flag bytes;
- exact 64-byte snapshots of the `+0x60` and `+0xA0` slots, as raw hex and float32 values;
- whether each matrix changed from the previous sample.

The source performs memory reads only. It does not write process memory, invoke game methods, alter flags, or install hooks. Its C syntax was checked with host Clang; it has not been executed against the Android process. To make the View-change comparison useful, the camera should be gently rotated during the short capture.

The probe is a runtime confirmation step for the statically recovered slots, not a new matrix-offset scan. It also preserves the dirty-flag caveat rather than silently treating every raw snapshot as a freshly recomputed getter result.

### 15.6 Supersession note

This section supersedes the earlier “native View/Projection storage unresolved” statements in §§11–14 **for the two individual matrix slots only**. It does not supersede the remaining qualifications about registration-name mapping, dirty/lazy refresh behavior, runtime patch state, or the still-unidentified VP slot.


## 16. Runtime matrix snapshot and World-to-Screen API audit (2026-12-27)

### 16.1 Runtime snapshot evidence

The eight-sample `camera_matrix_snapshot_probe` was executed by the user and returned:
- `COMPLETE_MATRIX_SNAPSHOTS,8`
- `EXPECTED_MATRIX_SNAPSHOTS,8`
- `TEST_STATUS,COMPLETE`

The manager, managed Camera, and native Camera pointers remained stable throughout:
- manager `0x896623c0`
- managed Camera `0x82eb1160`
- native Camera `0x6a4ffe90`

The resolved native slots were:
- View candidate `0x6a4ffef0` = native Camera + `0x60`
- Projection candidate `0x6a4fff30` = native Camera + `0xA0`

Every one of the 16 float32 values in each matrix was finite in every sample. View changed over the capture, including clear orientation changes. Projection remained bitwise identical across all eight samples.

Flag observations:
- `Camera+0x49E` (View-associated): `1` in every sample.
- `Camera+0x49C` (Projection-associated): `0` in every sample.

The dynamic View data and stable Projection data strongly corroborate the two semantic slot mappings. However, View's associated flag remaining set while the matrix changes means the flag's semantics cannot be reduced to a simple stale/not-stale boolean. External raw reads do not call the Unity getter, so equivalence with a getter-refreshed matrix is not yet proven.

The observed Projection matrix was:
```
0.7736207, 0,        0,         0
0,         1.732051, 0,         0
0,         0,       -1.00002,  -1
0,         0,       -0.200002,  0
```
Its x/y focal-term ratio is approximately 0.44677, consistent with the earlier portrait display diagnostics (720×1612, ratio approximately 0.44665). The y focal term corresponds to approximately 60° vertical FOV. This is a consistency check, not a substitute for reading Camera.pixelRect.

### 16.2 Static World-to-Screen wrapper findings

The dump.cs and ARM32 disassembly establish:
- Public `Camera.WorldToScreenPoint(Vector3)` is at RVA `0x9D1EB54`.
- It initializes a Vector3 output, passes eye selector `2`, and calls `WorldToScreenPoint_Injected` at RVA `0x9D1E764`.
- dump.cs explicitly defines `Camera.MonoOrStereoscopicEye.Mono = 2`; therefore this overload uses the Mono eye.
- Public `Camera.WorldToViewportPoint(Vector3)` is at RVA `0x9D1EBA0` and calls `WorldToViewportPoint_Injected` at RVA `0x9D1E860`, also with Mono eye `2`.
- Public `Camera.get_pixelRect()` is at RVA `0x9D1DF9C`. Its wrapper allocates a 16-byte output buffer, calls `get_pixelRect_Injected` at RVA `0x9D1E00C`, then copies the returned Rect to the caller.
- The injected wrappers resolve cached Unity internal-call pointers. The actual engine-side projection and pixel-rect logic resides in libunity; the managed wrapper itself does not implement the math.

### 16.3 Manual matrix-to-screen convention

The captured 16-float arrays use Unity Matrix4x4 column-major storage. Convert raw array `a` into logical rows as:
```
[a0, a4, a8,  a12]
[a1, a5, a9,  a13]
[a2, a6, a10, a14]
[a3, a7, a11, a15]
```

For world homogeneous position `w=(x,y,z,1)`:
```
viewPos = View × w
clip    = Projection × viewPos
ndcX    = clip.x / clip.w
ndcY    = clip.y / clip.w
screenX = pixelRect.x + (ndcX + 1) * pixelRect.width  / 2
screenY = pixelRect.y + (ndcY + 1) * pixelRect.height / 2
```
Require finite intermediates and `clip.w > 0` before division. Unity screen coordinates use a bottom-left origin; for a top-left-origin overlay, use `displayHeight - screenY`. Use the actual display height and the actual Camera.pixelRect; do not assume the camera fills the full display. The clip-space depth `clip.z/clip.w` is not the same quantity as the z distance returned by WorldToScreenPoint.

### 16.4 Next bounded validation

Camera chain and matrix slot offsets are sufficiently established. The next task is not another offset scan: obtain the actual pixelRect and compare manual Projection×View coordinates for an already-resolved player world position against Unity's WorldToScreenPoint/WorldToViewportPoint result for the same position, if the existing read-only runtime architecture can safely access those engine methods. Confirm y-origin and clipping behavior before implementing 2D boxes. No 2D-box implementation should be treated as validated before this comparison.


## 17. PixelRect semantics and native handler resolution boundary (2026-12-27)

### 17.1 PixelRect versus normalized rect

The target dump.cs declares:
- `Camera.rect` → `NativeProperty("NormalizedViewportRect")`.
- `Camera.pixelRect` → `NativeProperty("ScreenViewportRect")`.

UnityEngine.Rect fields are exactly four float32 values, laid out as x/y/width/height at offsets 0x00/0x04/0x08/0x0C.

The public pixelRect getter is RVA `0x9D1DF9C`. Its injected implementation is RVA `0x9D1E00C`. ARM32 disassembly of the public wrapper shows a 16-byte output area and a call to the injected wrapper. The injected wrapper resolves a cached internal-call function pointer and dispatches to it with Camera + output buffer. No pixelRect math is performed by these IL2CPP wrappers.

The camera dimensions have direct managed wrappers:
- `get_pixelWidth`: RVA `0x9D1E060`, `FreeFunction("CameraScripting::GetPixelWidth", HasExplicitThis=True)`.
- `get_pixelHeight`: RVA `0x9D1E0AC`, `FreeFunction("CameraScripting::GetPixelHeight", HasExplicitThis=True)`.

### 17.2 Static cache-slot recovery

The wrapper instructions use PC-relative literals to address their process-global cached function pointer slots in libil2cpp.so. Resolving both the read and write address paths gives:
- pixelWidth cache: `0x0A5BEE44`
- pixelHeight cache: `0x0A5BEE48`
- pixelRect_Injected cache: `0x0A5BEEAC`

These addresses are not Camera offsets. They are global lazy-resolution slots. When a slot is zero, the corresponding managed wrapper has not yet cached the result of the internal-call resolver; zero does not prove the native function does not exist.

### 17.3 New bounded read-only probe

Added repository source:
`FREEFIRE_PROJECT/TEST_BLOCKS/camera_icall_cache_probe.c`

It:
1. resolves the current libil2cpp.so and libunity.so module bases;
2. reads only the three cache slots above;
3. reports null/non-null pointer state and ARM/Thumb mode;
4. if a pointer resolves inside libunity.so .text, reads a 64-byte code window for offline disassembly.

It never invokes the target function, modifies memory, or installs a hook. Host Clang syntax validation passed:
`clang -std=c11 -O2 -Wall -Wextra -Wpedantic -fsyntax-only`.

Commit adding the test source:
`369e9079d325a43a9bc02f3ee91a7a88a141a183`.

### 17.4 Screen-coordinate convention from exact-version API docs

Unity 2018.4 documentation confirms:
- `Camera.rect` is normalized viewport placement (left/bottom 0 to right/top 1).
- `Camera.pixelRect` is camera placement in pixel coordinates.
- `WorldToViewportPoint` returns normalized coordinates relative to the camera, with bottom-left origin.
- `WorldToScreenPoint` returns screen pixel coordinates with bottom-left origin; its returned z is camera distance in world units.

Therefore the manual NDC-to-viewport-to-pixelRect mapping is:
```
u = (ndcX + 1) / 2
v = (ndcY + 1) / 2
screenX = pixelRect.x + u * pixelRect.width
screenY = pixelRect.y + v * pixelRect.height
```
Then convert y to the actual overlay's top-left origin using the actual full-display or viewport-local height, depending on overlay coordinate space. Require finite values and `clip.w > 0`. The clip-space `clip.z/clip.w` must not be confused with WorldToScreenPoint's z distance.

Exact-version references:
- Camera.pixelRect: https://docs.unity3d.com/es/2018.4/ScriptReference/Camera-pixelRect.html
- Camera.rect: https://docs.unity3d.com/kr/2018.4/ScriptReference/Camera-rect.html
- Camera.WorldToViewportPoint: https://docs.unity3d.com/jp/2018.4/ScriptReference/Camera.WorldToViewportPoint.html
- Camera.WorldToScreenPoint: https://docs.unity3d.com/jp/2018.4/ScriptReference/Camera.WorldToScreenPoint.html

### 17.5 Current boundary and next step

No actual pixelRect values or targetTexture state have yet been observed. The projection matrix aspect ratio is only a ratio check, not proof of a full-screen viewport or zero pixelRect offset. Run the one cache-slot probe. If the pixelRect pointer has already been resolved, its native handler can be disassembled from the captured code address. If unresolved, no function is called to populate it; exact handler recovery remains dependent on symbols or another static/runtime evidence source. Do not mark the World-to-Screen mapping fully validated until a same-position matrix/API coordinate comparison confirms it.


## 18. Resolved pixelRect handler and normalized viewport storage (2026-12-27)

### 18.1 Runtime-resolved native handlers

The user's cache probe returned three nonzero pointers inside libunity.so .text:
- pixelRect_Injected: Thumb pointer `0xE2581A21`, RVA `0x001B9A20`.
- pixelWidth: Thumb pointer `0xE2581AD9`, RVA `0x001B9AD8`.
- pixelHeight: Thumb pointer `0xE2581B71`, RVA `0x001B9B70`.

The 64-byte runtime code windows match the corresponding bytes in the exact current libunity.so image. This closes the native internal-call target resolution for these three getters. The cache probe only read pointers and code bytes; it did not call the target functions.

### 18.2 pixelRect native implementation

Disassembly of `0x001B9A20` shows that the resolved pixelRect handler delegates to ARM helper `0x0072E878`. That helper:
1. calls `0x0072E988` to obtain the base output-surface rectangle;
2. loads four float32 values from the camera object at decimal offset 948 (`0x3B4`);
3. scales the normalized viewport rectangle into the base output rectangle;
4. clamps/intersects the resulting rectangle with the base output bounds;
5. returns the resulting 16-byte Rect.

The four-float field at `NativeCamera+0x3B4` therefore strongly maps to `Camera.rect` / `NormalizedViewportRect`, not to pixelRect. This is directly consistent with the dump.cs property annotation and the native helper's use of those four values as normalized x/y/width/height.

Helper `0x0072E988` chooses the base output bounds according to camera render-target/display state. Its control flow examines camera-associated state at offsets including `+0x32C`, `+0x330`, and `+0x378`, then obtains width/height from the active target/display or screen path. These raw offsets remain unnamed until further evidence maps their fields.

### 18.3 pixelWidth / pixelHeight corroboration

The resolved pixelWidth handler at `0x001B9AD8` calls `0x0072EBA0` and returns the helper's Rect width at output offset `+0x08`. The pixelHeight handler at `0x001B9B70` calls the same helper and returns height at `+0x0C`. This supports the interpretation that the shared helper computes the active output-surface rectangle dimensions.

### 18.4 New runtime probe

Added `FREEFIRE_PROJECT/TEST_BLOCKS/camera_viewport_state_probe.c`.

The read-only probe resolves the current TH native Camera and reads:
- the 16-byte candidate normalized viewport Rect at `+0x3B4`;
- raw context words at `+0x32C`, `+0x330`, `+0x378`, and `+0x4C4`;
- raw byte at `+0x4D9`.

It does not assign semantics to the context words and does not write memory, call target functions, hook, or patch. Host Clang syntax validation passed with `-std=c11 -O2 -Wall -Wextra -Wpedantic -fsyntax-only`. The runtime probe has not yet been run.

Final source update commit: `7f63f1540d997b9021448bdce7dc6d9841b11d88`.

### 18.5 Remaining boundary

The normalized viewport input is strongly recovered, but the active base output surface is still selected through render-target/display state. Do not equate it with the full physical display or assume a null targetTexture without runtime evidence. The next bounded step is to inspect the viewport-state probe output, identify the active base-surface branch, and then perform a same-position manual-versus-Unity WorldToScreen comparison.


## 19. Runtime viewport result: full normalized rect and global display fallback

The user ran `camera_viewport_state_probe` against native Camera `0x6A2477C0`. The 16-byte read at `Camera+0x3B4` was exact and decoded as `(x=0, y=0, width=1, height=1)`; all four float32 values were finite. This is direct runtime evidence that the observed camera uses a full normalized viewport.

The same sample returned zero at `Camera+0x32C`, `+0x330`, and `+0x378`. Reinspection of the exact ARM helper control flow resolves the selected branch:

1. Helper `0x0072E988` calls accessor `0x0071905C` with the address of the +0x32C slot. The accessor loads the slot and returns null immediately if it is zero.
2. The helper then tests the camera's +0x330 pointer; zero skips that associated-object path.
3. It tests +0x378; zero skips that alternate context path.
4. It reaches the global display/screen fallback, obtains a global object, and invokes virtual methods at vtable byte offsets +0x5C and +0x60 for the two integer dimensions. It writes zero to output Rect x/y and the returned dimensions to width/height.

Thus the observed base output Rect is (0,0,displayWidth,displayHeight), sourced through the global display/screen fallback. The exact class identity and method names of that global object are not established; do not overlabel them.

The pixelRect helper at `0x0072E878` scales the normalized rect from +0x3B4 into this base Rect and clamps the result. With the observed normalized rect (0,0,1,1), the resulting pixelRect is therefore (0,0,displayWidth,displayHeight) for this sample. The numeric dimensions have not yet been directly measured through the active Unity path. The previously observed 720×1612 portrait dimensions and Projection aspect ratio are consistent with that result, but remain a consistency check rather than a direct pixelRect read.

The raw values +0x4C4=1 and byte +0x4D9=0 are not referenced by the inspected helper paths and remain semantically unknown. They must not be assigned meanings based on this observation.

The probe was read-only and reported no writes, calls, or hooks. This closes the normalized viewport and selected base-surface branch for this sample; the remaining camera task is to obtain numeric active output dimensions and perform a same-position manual-versus-Unity projection comparison.

## 20. Global display singleton accessor and vtable target probe (2026-12-27)

The global display/screen fallback reached by helper 0x0072E988 calls a Thumb accessor at libunity.so+0x002E49B8. Static Thumb decoding gives:

- PC-relative literal: 0x00C40F16;
- PC addition at the Thumb ADD instruction resolves the global slot to libunity.so+0x00F258D4;
- the accessor dereferences that slot and returns the singleton object pointer.

The caller reads the object's vtable, calls the function pointer at byte offset +0x5C, then calls the function pointer at +0x60. The first return value is stored as Rect width and the second as Rect height. These are safe operational labels from the call/dataflow; do not invent the singleton's exact class or native method names.

Added read-only runtime probe FREEFIRE_PROJECT/TEST_BLOCKS/camera_display_vtable_probe.c. It resolves the singleton from libunity base + 0x00F258D4, reads its vtable and the two method pointers, then captures 32 bytes from each method target. It makes no target calls and performs no writes, hooks, or patches. Host Clang syntax validation passed. Runtime execution is pending; use its returned method RVAs/code bytes for the next static disassembly step. Numeric dimensions are not yet directly measured.

## 21. Display virtual dimension methods are direct field getters

Runtime vtable probe result from the user:
- Display singleton slot: 0xE32ED8D4 (libunity base 0xE23C8000 + RVA 0x00F258D4);
- Display object: 0xDF477EE0;
- vtable: 0xE32839BC;
- width target: Thumb 0xE282F227, RVA 0x00467226;
- height target: Thumb 0xE282F22D, RVA 0x0046722C.

Static disassembly of the exact targets:

`0x00467226: ldr.w r0, [r0, #0xd0]; bx lr`

`0x0046722C: ldr.w r0, [r0, #0xd4]; bx lr`

Each virtual method is a trivial 32-bit field getter. Given the Display object in r0, the width method returns the value at object+0xD0 and the height method returns object+0xD4. The caller in helper 0x0072E988 stores these returned values as base output Rect width and height. Therefore DisplayObject+0xD0/+0xD4 are now directly mapped to the numeric dimensions consumed by Camera.pixelRect's global display fallback.

Added FREEFIRE_PROJECT/TEST_BLOCKS/camera_display_dimensions_probe.c. It reads the singleton object and the two fields five times at 50 ms intervals, without invoking target methods. Host Clang syntax validation passed; runtime result is pending. With the observed normalized Camera.rect=(0,0,1,1), the final pixelRect will be (0,0,width,height) once these values are returned.

## 22. Runtime display dimensions and numeric pixelRect derivation

The user executed `camera_display_dimensions_probe.c`. It read the global Display singleton and the two backing fields previously mapped by exact Thumb disassembly:

- Display object: `0xDF477EE0`;
- `Display+0xD0` width field at `0xDF477FB0`: `1612`;
- `Display+0xD4` height field at `0xDF477FB4`: `720`.

All five samples returned exactly 1612×720. The probe completed its plausibility check and confirmed no writes, calls, or hooks.

The same runtime camera sample had normalized viewport Rect `(0,0,1,1)`. Static disassembly established that the pixelRect helper scales this normalized Rect into the base output Rect returned by the global display fallback and clamps it to the base bounds. Therefore, for this sample, the derived pixelRect is `(x=0, y=0, width=1612, height=720)`.

Evidence distinction: width/height are direct runtime reads from the fields returned by the two native virtual getters; the final pixelRect tuple is derived from those reads, the runtime normalized rect, and the recovered helper dataflow. Unity's pixelRect getter itself was not invoked.

This establishes a landscape output surface, not a portrait one. The captured Projection matrix ratio `0.7736207/1.732051 ≈ 0.44677` agrees with `720/1612`, i.e. height/width. Earlier notes that interpreted this ratio as portrait evidence are superseded.

Next bounded task: determine whether a safe same-world-position comparison can be made between manual View×Projection math and Unity's WorldToScreenPoint/WorldToViewportPoint result. Avoid repeating the already-closed display and viewport probes.


## 23. Matrix convention and projection-wrapper analysis

### 23.1 Matrix storage convention

The exact UnityEngine.Matrix4x4 declaration in dump.cs maps offsets 0x00/0x04/0x08/0x0C to m00/m10/m20/m30, then 0x10 onward to m01/m11/etc. This establishes column-major float storage. The declared operator Matrix4x4.op_Multiply(Matrix4x4 lhs, Vector4 vector) is at RVA 0x9D62B54; its ARM32 implementation uses VFP/NEON multiply-accumulate instructions and writes a four-float Vector4 result, consistent with matrix-times-column-vector semantics.

### 23.2 Projection coefficients independently confirm the layout

The runtime Projection array was:

    0.7736207,0,0,0,
    0,1.732051,0,0,
    0,0,-1.00002,-1,
    0,0,-0.200002,0

Under the column-major mapping this yields m22=-1.00002, m32=-1, m23=-0.200002, and m33=0. The perspective divide therefore uses clip.w=-viewZ, as expected for Unity camera space where points in front have negative view-space Z. This is an independent numeric confirmation of the field-layout interpretation.

### 23.3 Manual World-to-Screen equations

For world homogeneous position p=(x,y,z,1):

    view = View × p
    clip = Projection × view
    ndcX = clip.x / clip.w
    ndcY = clip.y / clip.w
    u = (ndcX + 1) / 2
    v = (ndcY + 1) / 2
    screenX = pixelRect.x + u * pixelRect.width
    screenY_bottomLeft = pixelRect.y + v * pixelRect.height
    screenY_topLeft = 720 - screenY_bottomLeft

For this runtime sample pixelRect=(0,0,1612,720), so screenX=806*(1+ndcX) and screenY_topLeft=360*(1-ndcY). Require finite values and clip.w>0 before division. The Y conversion uses the measured output height 720, not the width 1612. Clip-space z/w is not WorldToScreenPoint's returned z distance.

### 23.4 Static recovery of native projection cache slots

The exact dump.cs wrapper RVAs are WorldToScreenPoint(Vector3)=0x9D1EB54, WorldToViewportPoint(Vector3)=0x9D1EBA0, WorldToScreenPoint_Injected=0x9D1E7FC, and WorldToViewportPoint_Injected=0x9D1E8F8. The public wrappers select Mono eye value 2. The injected wrappers lazily resolve their native internal calls; they only marshal arguments and dispatch, not calculate the projection. Independent ARM32 PC-relative decoding gives the cache slots WorldToScreenPoint_Injected at libil2cpp.so RVA 0x0A5BEEC4 and WorldToViewportPoint_Injected at RVA 0x0A5BEF40.

The associated ICall resolver strings are present in the exact libil2cpp binary. A zero cache value means the wrapper has not cached a target yet; it does not prove the native function is absent.

### 23.5 New read-only cache probe and boundary

Added FREEFIRE_PROJECT/TEST_BLOCKS/camera_projection_icall_probe.c. It reads only the two global cache slots and, if already populated with a pointer inside libunity.so .text, captures 64 bytes for static disassembly. It never invokes either engine method, writes memory, hooks, or patches. Host Clang syntax validation passed with -std=c11 -O2 -Wall -Wextra -Wpedantic -fsyntax-only.

Next: inspect any cached native target returned by the probe. If both are zero, do not invoke Unity engine code from an arbitrary Termux thread merely to populate them. The manual matrix formula is statically supported, but a same-position runtime comparison against Unity's API remains open.


## 24. Runtime-resolved WorldToScreenPoint native path (2026-12-27)

### 24.1 Runtime cache evidence

The user executed `camera_projection_icall_probe.c` and returned:

- WorldToScreenPoint_Injected cache slot RVA in libil2cpp: `0x0A5BEEC4`;
- runtime slot address: `0x9B74CEC4`;
- cached target: `0xE25822B1`, Thumb;
- target module: `libunity.so`;
- target RVA: `0x001BA2B0`;
- exact target code window: 64 bytes;
- WorldToViewportPoint_Injected slot RVA `0x0A5BEF40` remained zero.

The nonzero target directly proves that this process had resolved WorldToScreenPoint_Injected to executable Unity code. The zero WorldToViewportPoint slot means only unresolved/not yet invoked through that wrapper at the sample time.

### 24.2 Disassembled call chain

Thumb disassembly at `libunity.so + 0x001BA2B0` shows the native target preserving the camera object, input Vector3 pointer, eye selector, and output Vector3 pointer. It constructs temporary camera-related arguments and calls ARM helper `0x0073A7C8`.

ARM disassembly of `0x0073A7C8` shows it calling `0x0073F78C` to prepare camera data, then calling `0x006F010C`. The camera preparation path reads the normalized viewport rectangle beginning at native Camera offset `+0x3B4`, consistent with the separately recovered Camera.rect implementation.

### 24.3 Native projection implementation

The routine at `0x006F010C` is not a simple forwarding stub. Its VFP instruction sequence:
1. Loads point components and matrix coefficients.
2. Forms homogeneous projected components using multiply-accumulate operations.
3. Forms the homogeneous denominator from the fourth matrix row.
4. Takes the denominator's absolute value and compares it against a small threshold before perspective division.
5. Uses reciprocal/division arithmetic to scale the projected components.
6. Applies viewport rectangle and output-dimension values.
7. Writes a three-component result and returns a status indicator.

The instruction-level structure confirms that Unity's native WorldToScreenPoint path performs the same essential stages as the manually derived method: matrix projection, perspective divide, and viewport-to-screen conversion. It independently supports the column-vector / homogeneous-coordinate interpretation already established from Matrix4x4 metadata, operator disassembly, and the captured perspective coefficients.

### 24.4 What is and is not closed

**Closed statically:** the runtime-resolved injected target, its helper chain, the presence of native matrix arithmetic, a guarded perspective divide, and viewport/screen mapping.

**Not yet runtime-compared:** numerical equality between our manually calculated screen coordinates and Unity's WorldToScreenPoint result for the exact same world-space point. The native target was not called by the read-only probe. Do not invoke it from an arbitrary Termux thread merely to obtain a comparison.

Next step: proceed with manual W2S using the already validated player world positions and captured camera matrices, then validate its output under controlled movement and camera rotation. Do not repeat the already-resolved cache, display, viewport, or matrix-layout probes.


## 25. Integrated read-only player World-to-Screen probe prepared (2026-12-27)

Added `FREEFIRE_PROJECT/TEST_BLOCKS/player_world_to_screen_probe.c`.

The probe combines the established TH runtime chains without invoking engine code:

- Enumerates `PlayerNetwork` objects from `MatchGame.m_ReplicationEntitis` and emits the current local/teammate relationship labels.
- Resolves each player's Candidate-A Transform chain and reads its 0x30 hierarchy record.
- Interprets record position (+0x00), quaternion (+0x10), and scale (+0x20), then composes ancestor transforms to produce a **candidate** world position. Both raw local XYZ and composed XYZ are printed, with parent depth, so the composition hypothesis remains auditable.
- Reads native Camera View (+0x60), Projection (+0xA0), normalized viewport Rect (+0x3B4), and the Display dimensions from the already established singleton path.
- Applies the independently established column-major matrix-times-column-vector convention and maps the perspective-divided result through the normalized viewport to top-left-origin screen coordinates.
- Emits clip.w, projected screen XY, and whether the point lies inside the camera viewport.

Five snapshots are taken at 250 ms intervals. The code is strictly read-only: no Unity method invocation, writes, hooks, patches, or overlay rendering.

**Validation boundary:** the camera matrix convention, projection path, viewport mapping, and dimension source are already supported by prior static/runtime evidence. The new integration's runtime output is still pending. In particular, ancestor-composed world XYZ must be checked against controlled player movement and camera rotation before treating it as closed. The probe intentionally labels it `COMPOSED_CANDIDATE`.

No further camera cache, viewport, display, or matrix-layout discovery is needed. The next review should use this one probe's output to decide whether the world-position composition and resulting screen coordinates are coherent.


## 26. Integrated probe failure — unaligned IL2CPP class-name pointer (2026-12-27)

The first integrated probe returned a valid MatchGame/replication-dictionary context (count 44, entries array length 89) but zero values whose resolved class name was `PlayerNetwork`.

**Correction:** PlayerNetwork enumeration from `MatchGame.m_ReplicationEntitis` at `+0x6C` was already established by archived probes and must not be reopened. The inheritance path is `PlayerNetwork : Player : AttackableEntity : COWReplicationEntity : ReplicationEntity : Entity`, so PlayerNetwork values are compatible with the dictionary's declared base type.

The exact new-probe defect was that `read_remote_string()` called the aligned `ptr_ok()` predicate on an IL2CPP class-name `char*`. Such strings may be unaligned. The established `playernetwork_transform_probe.c` uses `string_ptr_ok()` to validate the address range without requiring alignment, and the established `transform_motion_correlation_probe.c` also reads class-name strings without an alignment restriction. The integrated probe accidentally reintroduced the previously corrected bug, rejecting valid class-name pointers before comparing the string.

Thus `PLAYERNETWORK_COUNT=0` was a class-name reader failure, not a registry-layout or inheritance problem. The erroneous integrated source was removed. Do not repeat PlayerNetwork discovery, identity classification, or Transform tests; reuse the archived, validated `transform_motion_correlation_probe.c` and the accepted Candidate-A XYZ result. The integration should consume those established paths and retain the unaligned string-pointer correction.

## 27. Bounded manual W2S candidate probe (2026-12-27)

Added `FREEFIRE_PROJECT/TEST_BLOCKS/th_manual_w2s_candidate_probe.c`.

The probe combines only previously established paths:
- active `PlayerNetwork` enumeration from `MatchGame.m_ReplicationEntitis`, with unaligned class-name string pointers accepted by range validation;
- Candidate-A Transform record XYZ at `+0x00/+0x04/+0x08`, with parent index printed for audit;
- managed Camera chain through `MatchGame+0x78`, manager `+0x10`, and managed Camera cached native pointer `+0x08`;
- native View `+0x60`, Projection `+0xA0), normalized viewport `+0x3B4), and raw dirty flags;
- Display singleton and dimensions through the already recovered `libunity+0x00F258D4` slot and Display object `+0xD0/+0xD4);
- manual column-major matrix-times-column-vector projection and top-left-origin screen conversion.

No PlayerNetwork, Transform, XYZ, matrix-slot, viewport, or Display discovery is repeated. No Unity function is invoked and no memory is written.

**Boundary:** the Transform record XYZ is output as `UNCOMPOSED`, not as proven world position. The calculated screen XY is consequently marked candidate-only. The probe does not compose parent transforms, compare against Unity's WorldToScreenPoint at runtime, or draw 2D boxes. Dirty flags are read but not refreshed; raw matrices may be stale when a corresponding flag is set.

The source commit is `6ace14bc252d5a14bd187b8ef9eab59e2e9d620c`. Compiler syntax validation and user runtime execution remain pending.
