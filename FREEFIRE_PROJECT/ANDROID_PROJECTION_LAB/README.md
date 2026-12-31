# FFTH Projection Overlay Lab

Android foreground-service overlay renderer for controlled spatial snapshots.

## Current implementation

- Requests Android's official display-over-other-apps permission.
- Runs a foreground service and attaches a full-screen WindowManager view with TYPE_APPLICATION_OVERLAY.
- Loads a JSON replay/capture snapshot through Android's document picker.
- Uses the supplied Unity View and Projection matrices, normalized viewport, and capture display dimensions.
- Projects eight 3D world-space bounds corners per entity, then derives the screen-space rectangle from their extrema.
- Rejects malformed/non-finite input and any box with a corner behind the camera plane (clip.w <= 0).
- Draws rectangles and labels above other apps; supports explicit stop.

## Input-source boundary

The app currently consumes an offline/replay JSON snapshot. It does not read another process or connect to the game-memory driver. This isolates renderer correctness from acquisition correctness. The exact input contract is documented in SNAPSHOT_FORMAT.md.

## Build

Use JDK 17, Gradle 8.9, Android Gradle Plugin 8.7.3, and Android SDK 35:

    gradle --no-daemon assembleDebug
