# TermuxActivity context-menu integration patch

## Target method

~~~smali
.method public final onCreateContextMenu(Landroid/view/ContextMenu;Landroid/view/View;Landroid/view/ContextMenu$ContextMenuInfo;)V
~~~

Parameters are p0 = Activity, p1 = ContextMenu, p2 = View, and p3 = ContextMenuInfo. The original method later reuses parameter aliases, so preserve both required references in independent local registers.

## Validated hook for the supplied method

At method entry:

~~~smali
.registers 10

move-object v4, p0
move-object v5, p1
~~~

Immediately before the method's final return-void (not the early return in the no-session branch):

~~~smali
invoke-static {v4, v5}, Lcom/termux/overlay/OverlayMenuInstaller;->install(Landroid/content/Context;Landroid/view/ContextMenu;)V
~~~

Why both saves are necessary:
- The original .registers 8 leaves only v0-v3 as independent locals; v4 aliases p0. The larger register count makes v4 independent.
- The original method later overwrites p0 with a boolean result.
- The original method also overwrites p1 with a MenuItem result near its end. Saving p1 in v5 preserves the original ContextMenu.

The user confirmed that this corrected variant no longer crashes and that the menu action successfully displays the overlay.

## Manifest and runtime test

Add the service inside the existing application:

~~~xml
<service
    android:name="com.termux.overlay.OverlayService"
    android:exported="false" />
~~~

Ensure android.permission.SYSTEM_ALERT_WINDOW is declared once at manifest level. Grant Display over other apps in Android Settings, rebuild/sign/install the APK, then open the TerminalView context menu and tap Show test rectangle.

**Runtime result:** the user confirmed that the green rectangle appeared on-device on 2026-12-28. See RUNTIME_VALIDATION.md for the full failure/fix record.
