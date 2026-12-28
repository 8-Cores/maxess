# Termux Overlay Host

**Status: static Android overlay smoke test passed on-device (2026-12-28).** The user rebuilt and installed the modified Termux APK, opened the TerminalView context menu, selected **Show test rectangle**, and confirmed that the green rectangle appeared.

This is an isolated Android UI/IPC experiment, separate from the Free Fire runtime probes. The C client defines the native-to-Android message protocol; the Android socket receiver is still pending, so the client is not yet end-to-end operational.

## Architecture

Termux hosts the native C process. Android OverlayService owns the WindowManager window and custom View. Native C does not call WindowManager directly. The planned bridge is an abstract-namespace Unix domain socket named @termux_overlay_v1. The C client sends one newline-terminated command per connection; the Android service-side receiver will parse it and update the View on the main thread.

## Contents

- smali/com/termux/overlay/OverlayService.smali — overlay service and window lifecycle.
- smali/com/termux/overlay/OverlayService$OverlayView.smali — custom Canvas view; currently draws one fixed green outline.
- smali/com/termux/overlay/OverlayMenuInstaller.smali — adds the launch row to the TerminalView context menu.
- smali/com/termux/overlay/OverlayMenuClickListener.smali — starts the service from the Activity context.
- AndroidManifest.service-snippet.xml — service declaration.
- TermuxActivity.context-menu.patch.md — Activity hook and register preservation.
- RUNTIME_VALIDATION.md — implementation history, failure diagnoses, fixes, and test evidence.
- IPC_PROTOCOL.md — socket and command contract.
- c/overlay_client.c — native C command-line client.

## APK integration

1. Copy all four Smali classes into the active Smali root containing TermuxActivity.smali.
2. Add the service declaration inside the existing application element.
3. Ensure SYSTEM_ALERT_WINDOW is declared once at manifest level.
4. Patch TermuxActivity.onCreateContextMenu as described in TermuxActivity.context-menu.patch.md.
5. Rebuild, sign, install, and grant Android's Display over other apps special access.

### Activity register rule

The method has four parameter registers. With .registers 8, v4 aliases p0; the original method later overwrites p0. The tested hook uses .registers 10, saves Activity and ContextMenu at entry in v4 and v5, then calls the installer with {v4, v5} immediately before the final return.

### LayoutParams constructor rule

Use the five-argument constructor <init>(IIIII)V to set width, height, type, flags, and pixel format. The instance plus five arguments occupy six consecutive registers, so use invoke-direct/range {v1 .. v6}. Validated values:

- width / height: -1 / -1 (match parent)
- type: 0x7f6 (2038, TYPE_APPLICATION_OVERLAY)
- flags: 0x118 (NOT_FOCUSABLE | NOT_TOUCHABLE | LAYOUT_IN_SCREEN)
- format: -3 (PixelFormat.TRANSLUCENT)
- gravity: 0x33 (top-left)

## Build the C client

In Termux, after downloading c/overlay_client.c:

~~~
clang -std=c11 -O2 -Wall -Wextra -Werror overlay_client.c -o overlay_client
./overlay_client rect 32 100 218 400
./overlay_client clear
~~~

The source is stored in this repository. The commands compile the client, but sending commands will only succeed after the Android service-side LocalServerSocket receiver is implemented and running.

## Verified and pending

**Verified on-device**
- Termux starts after the Activity hook is applied.
- Show test rectangle appears and starts the service.
- The service creates a valid application-overlay window.
- The green rectangle is visibly rendered over the screen.

**Not yet implemented or verified**
- Android-side socket server and message parser.
- Dynamic rectangle coordinates in OverlayView.
- Multiple rectangles, update cadence, and clear behavior through IPC.
- Service lifecycle/reconnect behavior for the C client.
- JNI is not used; the selected bridge is LocalSocket / AF_UNIX.

Do not describe the C-to-Android bridge as working until the receiver is implemented and a live C command visibly changes the rectangle.
