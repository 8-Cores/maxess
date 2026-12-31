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


## Live Termux reader (root)

The app's **تشغيل القارئ الحي** action launches the Termux-built reader through `su` and consumes its JSON Lines output over the child process stdout pipe. No TCP listener, port, network permission, or external sender is involved.

Build the helper on the device from the repository checkout:

```sh
mkdir -p "$HOME/ffth_camera"
clang -std=c11 -O2 -Wall -Wextra -Wpedantic \
  "$HOME/8-Cores/maxess/FREEFIRE_PROJECT/TEST_BLOCKS/th_live_reader_jsonl_probe.c" \
  -o "$HOME/ffth_camera/th_live_reader_jsonl_probe" -lm
```

Grant the app root access in KernelSU when prompted, then use the live-reader action. The app expects the default Termux path `/data/data/com.termux/files/home/ffth_camera/th_live_reader_jsonl_probe`.

**Current limitation:** live mode verifies and reports PID, entity count, and camera dirty flags. It deliberately does not draw boxes: Candidate-A XYZ is still uncomposed, and no validated upper/lower box anchors exist. Offline JSON snapshots remain available for renderer tests.
