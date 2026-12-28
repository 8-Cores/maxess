# Runtime validation record — 2026-12-28

## Final result

**PASS — static Android overlay displayed on the user's device.**

The user confirmed that after rebuilding and installing the modified Termux APK, opening the TerminalView context menu and selecting Show test rectangle caused the green rectangle to appear. This validates the static OverlayService → WindowManager → custom View rendering path.

## Integration and failure history

### 1. Activity hook register alias

The first Activity hook caused a launch crash because the method used .registers 8; with four parameter registers, v4 aliased p0. The original method later overwrote p0, so it could not safely be used as the Activity reference at the end.

The supplied method also overwrote p1 with a MenuItem result near its end. Preserving only p0 was insufficient.

**Working fix:** at method entry:

~~~smali
.registers 10
move-object v4, p0
move-object v5, p1
~~~

Immediately before the final return:

~~~smali
invoke-static {v4, v5}, Lcom/termux/overlay/OverlayMenuInstaller;->install(Landroid/content/Context;Landroid/view/ContextMenu;)V
~~~

This retains the Activity and original ContextMenu in independent local registers.

### 2. Wrong MenuItem passed as ContextMenu

Logcat reported IncompatibleClassChangeError because MenuItemImpl was treated as android.view.Menu. Root cause: move-result-object p1 replaced the original ContextMenu reference. Saving the original p1 into v5 at method entry fixed the argument.

### 3. Invalid Window type

Logcat reported WindowManager.InvalidDisplayException: specified window type -1 is not valid. The earlier three-argument LayoutParams constructor did not set the window type. The fix was to use the five-argument constructor, supplying width, height, type, flags, and format explicitly:

~~~smali
const/4 v2, -0x1
const/4 v3, -0x1
const/16 v4, 0x7f6
const/16 v5, 0x118
const/4 v6, -0x3
new-instance v1, Landroid/view/WindowManager$LayoutParams;
invoke-direct/range {v1 .. v6}, Landroid/view/WindowManager$LayoutParams;-><init>(IIIII)V
~~~

The range form is required because the receiver plus five constructor arguments occupy six registers, exceeding the five-register limit of ordinary invoke instructions.

## Final validated configuration

- Window type: 0x7f6 / 2038 / TYPE_APPLICATION_OVERLAY.
- Width and height: -1, -1 (match parent).
- Flags: 0x118 (NOT_FOCUSABLE | NOT_TOUCHABLE | LAYOUT_IN_SCREEN).
- Pixel format: -3 (PixelFormat.TRANSLUCENT).
- Gravity: 0x33 (top-left).
- View: custom OverlayService$OverlayView, green 4 px stroke rectangle at (32,100)–(250,500).
- Service start: explicit Intent from the Activity context-menu listener.
- Service declaration: exported=false; overlay permission is granted as special app access in Android Settings.

## Evidence boundaries

**Proven by the user's device test:** app launch, context-menu action, service creation, application-overlay window creation, and visible static rectangle.

**Not yet proven:** clean service teardown under every lifecycle path; dynamic geometry; multiple boxes; IPC; C-to-Android delivery; performance or frame pacing.

No JNI bridge or LocalSocket server has been implemented. The next engineering stage is the Android-side receiver matching IPC_PROTOCOL.md, followed by a live C client test. Do not treat the C client source as operational until that end-to-end test passes.
