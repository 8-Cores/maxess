# TermuxActivity context-menu integration patch

## Verified target

The supplied `classes.dex` is Termux DEX (DEX 035). It contains `com.termux.app.TermuxActivity` and the context-menu method:

```smali
.method public final onCreateContextMenu(Landroid/view/ContextMenu;Landroid/view/View;Landroid/view/ContextMenu$ContextMenuInfo;)V
```

The existing `onCreateOptionsMenu` path calls `mTerminalView.showContextMenu()`. The overlay action belongs in the TerminalView context menu.

## Required Smali files

Copy **all four** files from this directory into the matching package path under the decoded APK's active Smali root:

- `smali/com/termux/overlay/OverlayService.smali`
- `smali/com/termux/overlay/OverlayService$OverlayView.smali`
- `smali/com/termux/overlay/OverlayMenuInstaller.smali`
- `smali/com/termux/overlay/OverlayMenuClickListener.smali`

The two launcher files are separate classes. Having only the Service and OverlayView files in the APK is not sufficient.

## Correct insertion (preserves the Activity reference)

In the decoded `com/termux/app/TermuxActivity.smali`, locate the method above. Its original declaration uses `.registers 8`, and its body reuses `p0` as a result register (`move-result p0`). Therefore, do **not** pass `p0` at the end of the method: it no longer reliably contains the Activity reference.

Make these two edits only within this method:

1. Change `.registers 8` to `.registers 9`.
2. Immediately after the register declaration, save the Activity reference in the newly available local register:

```smali
    .registers 9

    move-object v4, p0
```

Then, immediately before the method's final `return-void`, add:

```smali
    invoke-static {v4, p1}, Lcom/termux/overlay/OverlayMenuInstaller;->install(Landroid/content/Context;Landroid/view/ContextMenu;)V
```

Do not add this call before the early `return-void` in the `:cond_7` branch, which exits when there is no current terminal session. Do not modify `onContextItemSelected`.

Increasing the register count from 8 to 9 creates local register `v4`; parameter aliases are adjusted by Smali automatically. The saved `v4` retains the Activity even after the original code overwrites `p0`.

## Manifest

Inside the existing `<application>` element, retain the service declaration:

```xml
<service
    android:name="com.termux.overlay.OverlayService"
    android:exported="false" />
```

The `SYSTEM_ALERT_WINDOW` permission must also be declared at manifest level. Do not duplicate either entry if already present.

## Build and test

1. Confirm all four Smali classes are in the same DEX root as TermuxActivity.
2. Apply the register-preserving method patch above.
3. Rebuild and sign the APK.
4. Enable Android Settings → Apps → Termux → Display over other apps.
5. Open Termux, open the TerminalView context menu, and tap **Show test rectangle**.
6. Expected result: a transparent full-screen overlay with a fixed green outline rectangle. The current flags allow touch events to pass through.

## Scope

This is a static overlay-host smoke test only. It does not yet connect C, JNI, or LocalSocket. Runtime success is not claimed until the rebuilt APK is launched and the rectangle is observed.


## Runtime validation update (2026-12-28)

The user confirmed that Termux launches normally after applying the patch. The successful register allocation is:

```smali
.registers 9

move-object v4, p0
```

and the installer call immediately before the final return is:

```smali
invoke-static {v4, p1}, Lcom/termux/overlay/OverlayMenuInstaller;->install(Landroid/content/Context;Landroid/view/ContextMenu;)V
```

Why this matters: with the original `.registers 8` and four parameter registers (`p0`–`p3`), only `v0`–`v3` were local registers; `v4` aliased `p0`. Increasing the count to 9 creates a distinct local `v4`, preserving the Activity reference even though the original method later reuses `p0` for a boolean result. Passing the overwritten `p0` caused the launcher call to receive the wrong object and crash.

**Validated:** APK launches after this exact register-preserving integration.

**Not yet validated:** opening the TerminalView context menu, seeing **Show test rectangle**, tapping it, and observing the overlay. Do not describe the overlay itself as working until those steps are confirmed.
