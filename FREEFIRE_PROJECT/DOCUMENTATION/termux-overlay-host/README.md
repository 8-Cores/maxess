# Termux Overlay Host — isolated integration package

**Status:** static overlay host plus an in-app context-menu launcher are committed; the integrated APK still requires rebuild and runtime validation.

## Purpose

Add a minimal Android overlay host to the Termux APK so an Android View can draw a test rectangle. The eventual C-to-Android data bridge is deliberately not included yet.

## Files in this directory

- smali/com/termux/overlay/OverlayService.smali — creates and removes a full-screen transparent application-overlay window.
- smali/com/termux/overlay/OverlayService$OverlayView.smali — custom View; draws one fixed green outline rectangle.
- smali/com/termux/overlay/OverlayMenuInstaller.smali — adds the launcher row to TermuxActivity's existing TerminalView context menu.
- smali/com/termux/overlay/OverlayMenuClickListener.smali — starts OverlayService from the visible Activity when the row is tapped.
- TermuxActivity.context-menu.patch.md — exact integration point and build/test procedure.
- AndroidManifest.service-snippet.xml — service declaration to add inside the existing application element.
- This document — integration notes, corrections, and validation boundaries.

## Exact APK changes

1. Add both Smali files under the same Smali root that contains the existing Termux classes (for example, smali/com/termux/overlay/). If the APK uses multiple DEX roots, keep both files in one root.
2. Add the service declaration from AndroidManifest.service-snippet.xml inside the existing application element. Do not add a second application element.
3. Keep the already-present android.permission.SYSTEM_ALERT_WINDOW declaration. Do not duplicate it.
4. Rebuild and sign the APK using MT Manager.

The service is declared exported=false; it is started from inside the Termux app process. The launcher is an item titled **Show test rectangle** added to the existing TerminalView context menu. Apply the one-line TermuxActivity insertion documented in TermuxActivity.context-menu.patch.md; the helper and listener avoid modifying the existing onContextItemSelected implementation.

## Runtime behavior

- Checks Settings.canDrawOverlays(context); if access is absent, it stops without creating a window.
- Uses WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY (0x7f6).
- Uses a translucent pixel format and flags 0x118: not focusable, not touchable, and layout in screen.
- The View draws a green 4 px stroke rectangle from (32, 100) to (250, 500), in view pixels.
- The window is full-screen and transparent outside the rectangle.
- onStartCommand returns START_NOT_STICKY.

## Important corrections from the first draft

- Canvas.drawRect has six argument registers including the receiver. The corrected source uses invoke-virtual/range {v0 .. v5}, with the six registers made contiguous. This fixes the reported maximum-of-5-registers assembler error.
- Paint.setStyle takes a Paint.Style object, not an integer. The corrected source loads Paint$Style.STROKE with sget-object.
- The service checks overlay permission before calling WindowManager.addView.
- The window flags include FLAG_NOT_TOUCHABLE, so the overlay does not intercept touches.

## Not included / not yet verified

- No JNI or LocalSocket bridge from C.
- No dynamic rectangle list or coordinate protocol.
- No standalone Activity or launcher icon. The context-menu helper files are provided, but the one-line call must still be inserted into the decoded TermuxActivity.smali.
- No foreground-service notification. Test the lifecycle in the foreground first; long-running background behavior on modern Android needs a separate foreground-service design and target-SDK review.
- No claim that the source assembles successfully against the exact APK until MT Manager rebuild output is checked.
- No APK modification, signing, installation, or runtime test was performed by this repository update.

## Validation checklist

- [ ] Both Smali files are in the intended DEX root.
- [ ] Manifest service entry is inside application.
- [ ] APK rebuild completes without Smali errors.
- [ ] APK installs and retains the overlay special-access permission.
- [ ] The TermuxActivity context-menu insertion is applied.
- [ ] The context menu displays **Show test rectangle**.
- [ ] Tapping the row starts OverlayService.
- [ ] The green test rectangle appears and touches pass through it.
- [ ] Service stop removes the overlay cleanly.
