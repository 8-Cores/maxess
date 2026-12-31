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

The app supports both offline/replay JSON and a continuous local telemetry stream. The foreground service listens only on 127.0.0.1:47621 and consumes newline-delimited schema-1 snapshots. It does not read another process or connect to the game-memory driver. The receiver and protocol are documented in TELEMETRY_STREAM.md.

The receiver is implemented; a verified in-game telemetry producer is not yet present in this repository. A controlled test build must publish coherent matrices, viewport, display dimensions, and entity world-space corners to the local endpoint before this can be called a live game feed.

## Build

Use JDK 17, Gradle 8.9, Android Gradle Plugin 8.7.3, and Android SDK 35:

    gradle --no-daemon assembleDebug
