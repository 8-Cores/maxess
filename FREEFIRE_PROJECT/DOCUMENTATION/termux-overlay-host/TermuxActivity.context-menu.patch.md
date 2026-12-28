# TermuxActivity context-menu integration patch

## Verified target

The supplied `classes.dex` was identified as Termux DEX (DEX 035). It contains:

- `com.termux.app.TermuxActivity`
- `onCreateContextMenu(Landroid/view/ContextMenu;Landroid/view/View;Landroid/view/ContextMenu$ContextMenuInfo;)V`
- `onContextItemSelected(Landroid/view/MenuItem;)Z`

The existing `onCreateOptionsMenu` path calls `mTerminalView.showContextMenu()`. The overlay action therefore belongs in the TerminalView context menu, not in a newly invented toolbar menu.

## Add these source files

Copy both files into the same Smali root as `TermuxActivity.smali`:

- `smali/com/termux/overlay/OverlayMenuInstaller.smali`
- `smali/com/termux/overlay/OverlayMenuClickListener.smali`

Keep the previously added `OverlayService.smali` and `OverlayService$OverlayView.smali`.

## One-line insertion

Open `com/termux/app/TermuxActivity.smali` and locate:

```smali
.method public onCreateContextMenu(Landroid/view/ContextMenu;Landroid/view/View;Landroid/view/ContextMenu$ContextMenuInfo;)V
```

Insert this call **after the existing menu-building code and immediately before the method's final `return-void`**:

```smali
invoke-static {p0, p1}, Lcom/termux/overlay/OverlayMenuInstaller;->install(Landroid/content/Context;Landroid/view/ContextMenu;)V
```

No local-register increase is required: the call uses only parameter registers `p0` (the Activity/Context) and `p1` (the ContextMenu). Do not insert it into `onCreateOptionsMenu`.

If the method has more than one reachable `return-void`, place the call before each return that exits after the original menu has been populated. Do not place it before a branch that exits without creating the context menu.

## Click behavior

The installer adds a menu row titled **Show test rectangle**. Its listener starts the already-registered, non-exported `OverlayService` from the visible Termux Activity context. The listener returns `true` to mark the menu action handled. The original `onContextItemSelected` implementation remains untouched.

## Build and test

1. Confirm the Manifest still contains `SYSTEM_ALERT_WINDOW` and the service declaration from `AndroidManifest.service-snippet.xml`.
2. Rebuild and sign the APK.
3. Open Android Settings → Apps → Termux → Display over other apps; enable access.
4. Open Termux, open the TerminalView context menu, and tap **Show test rectangle**.
5. Expected result: a transparent full-screen overlay with a fixed green outline rectangle. Tap-through is enabled by the current window flags.
6. Stop Termux or force-stop the app to verify Android removes the window.

## Scope and limitations

- This is only a static overlay-host smoke test. It does not connect C, JNI, or a LocalSocket.
- The menu action is started from a user-visible Activity interaction; do not trigger it from a background receiver.
- If the context menu does not show the row, first verify the insertion is in the correct `onCreateContextMenu` method and that all new Smali files are in the same DEX root.
- If the service starts but no rectangle appears, check special overlay access and Logcat for `OverlayService` exceptions.
