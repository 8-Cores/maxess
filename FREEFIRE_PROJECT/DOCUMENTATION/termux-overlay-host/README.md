# Termux Overlay Host — isolated integration package

**Status:** initial static source package; not yet built into or tested inside the user's APK.

## Purpose

Add a minimal Android overlay host to the Termux APK so an Android View can draw a test rectangle. The eventual C-to-Android data bridge is deliberately not included yet.

## Files in this directory

- smali/com/termux/overlay/OverlayService.smali — creates and removes a full-screen transparent application-overlay window.
- smali/com/termux/overlay/OverlayService$OverlayView.smali — custom View; draws one fixed green outline rectangle.
- AndroidManifest.service-snippet.xml — service declaration to add inside the existing application element.
- This document — integration notes, corrections, and validation boundaries.

## Exact APK changes

1. Add both Smali files under the same Smali root that contains the existing Termux classes (for example, smali/com/termux/overlay/). If the APK uses multiple DEX roots, keep both files in one root.
2. Add the service declaration from AndroidManifest.service-snippet.xml inside the existing application element. Do not add a second application element.
3. Keep the already-present android.permission.SYSTEM_ALERT_WINDOW declaration. Do not duplicate it.
4. Rebuild and sign the APK using MT Manager.

The service is declared exported=false; it is intended to be started by a component running inside the Termux app process. This package does not yet add a launcher Activity, broadcast receiver, or call site in TermuxActivity. Therefore, adding these files alone does not provide a user-facing way to start the service. The next integration step must add a controlled in-app start action before expecting the rectangle to appear.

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
- No start button, Activity, or TermuxActivity patch.
- No foreground-service notification. Test the lifecycle in the foreground first; long-running background behavior on modern Android needs a separate foreground-service design and target-SDK review.
- No claim that the source assembles successfully against the exact APK until MT Manager rebuild output is checked.
- No APK modification, signing, installation, or runtime test was performed by this repository update.

## Validation checklist

- [ ] Both Smali files are in the intended DEX root.
- [ ] Manifest service entry is inside application.
- [ ] APK rebuild completes without Smali errors.
- [ ] APK installs and retains the overlay special-access permission.
- [ ] An in-app caller starts OverlayService.
- [ ] The green test rectangle appears and touches pass through it.
- [ ] Service stop removes the overlay cleanly.
