# Android Projection Lab

Standalone Android application for exercising a native C projection pipeline and Canvas rectangle renderer with synthetic fixtures.

## Scope

- C core embedded through JNI.
- Column-major matrix × column-vector arithmetic.
- Guarded homogeneous divide and top-left screen-coordinate mapping.
- Synthetic entity labels and sample rectangles.
- GitHub Actions debug APK build and artifact upload.

This application does not attach to, launch, or inspect another process. It contains no game driver client, `/dev/phmeop` access, game-memory reader, overlay permission, hooks, or live replication feed. Its identity-matrix fixture validates the JNI arithmetic path and screen mapping/drawing only; it is not a live-game camera or player-position validation.

## Build

Requires JDK 17, Gradle 8.9, Android SDK platform 35, Build Tools 35.0.0, NDK 27.0.12077973, and CMake 3.22.1.

```sh
gradle assembleDebug
```

Workflow: `.github/workflows/ffth-projection-lab.yml`. It builds on app-branch pushes, relevant pull requests, manual dispatch, and `projection-lab-v*` tags. The APK is uploaded as `projection-lab-debug-apk`.


CI note: the first Actions attempt stopped during the Android SDK setup action before Gradle compilation. The workflow now uses the runner-provided Android SDK manager directly and accepts licenses before installing the pinned packages.
