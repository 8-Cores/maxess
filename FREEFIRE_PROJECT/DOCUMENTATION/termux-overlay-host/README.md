# Termux Overlay Host — isolated integration package

**Status:** four Smali classes and integration documentation are committed. The user applied the register-preserving Activity hook, rebuilt the APK, and confirmed that Termux now launches normally. Context-menu and overlay rendering validation remain pending.

## Purpose

Add a minimal Android overlay host to the Termux APK so an Android View can draw a test rectangle. The C-to-Android data bridge is deliberately out of scope.

## Files in this directory

- `smali/com/termux/overlay/OverlayService.smali` — creates and removes a full-screen transparent application-overlay window.
- `smali/com/termux/overlay/OverlayService$OverlayView.smali` — custom View that draws one fixed green outline rectangle.
- `smali/com/termux/overlay/OverlayMenuInstaller.smali` — adds the launcher row to TermuxActivity's existing TerminalView context menu.
- `smali/com/termux/overlay/OverlayMenuClickListener.smali` — starts OverlayService from the visible Activity when the row is tapped.
- `TermuxActivity.context-menu.patch.md` — exact integration instructions, including preservation of the Activity register.
- `AndroidManifest.service-snippet.xml` — service declaration for the existing application element.

## Required APK changes

1. Copy **all four** Smali files into `smali/com/termux/overlay/` under the same active Smali root that contains `TermuxActivity.smali`. If the APK has multiple DEX roots, use the root containing TermuxActivity.
2. Add the service declaration from `AndroidManifest.service-snippet.xml` inside the existing `<application>` element.
3. Ensure `android.permission.SYSTEM_ALERT_WINDOW` is declared at manifest level; do not duplicate it.
4. Patch `TermuxActivity.onCreateContextMenu` exactly as described in `TermuxActivity.context-menu.patch.md`.

**Important register detail:** the supplied TermuxActivity method uses `.registers 8` and later overwrites `p0` with `move-result p0`. The safe patch changes it to `.registers 9`, saves the Activity at entry using `move-object v4, p0`, and invokes the installer using `{v4, p1}` before the final return. Passing `p0` at the end is incorrect because it may no longer refer to the Activity.

## Runtime behavior

- Checks `Settings.canDrawOverlays(context)`; if access is absent, it stops without creating a window.
- Uses `WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY` (`0x7f6`).
- Uses translucent pixel format and flags `0x118`: not focusable, not touchable, and layout in screen.
- Draws a green 4 px outline rectangle from (32, 100) to (250, 500), in view pixels.
- The window is full-screen and transparent outside the rectangle.
- `onStartCommand` returns `START_NOT_STICKY`.

## Not included / not yet verified

- No JNI or LocalSocket bridge from C.
- No dynamic rectangle list or coordinate protocol.
- No foreground-service notification; validate the foreground interaction first.
- No claim of successful APK rebuild, installation, or runtime display. These remain device-side validation steps.

## Validation checklist

- [ ] All four Smali classes are present in the active DEX root.
- [ ] Activity hook saves `p0` into `v4` and calls installer with `{v4, p1}`.
- [ ] Manifest service entry is inside the existing application element.
- [ ] Overlay special access is enabled in Android Settings.
- [ ] APK rebuild and signing complete without errors.
- [ ] Termux context menu displays **Show test rectangle**.
- [ ] Tapping the row starts OverlayService and displays the green rectangle.
- [ ] Service stop removes the overlay cleanly.
