# Local telemetry stream

The overlay now supports a continuous, same-device TCP input stream in addition to the offline JSON picker.

## Receiver

1. Install and open the lab APK.
2. Grant **Display over other apps**.
3. Press **تشغيل استقبال Telemetry الحي**.
4. The foreground service binds only to `127.0.0.1:47621` (loopback). It does not listen on Wi-Fi or mobile interfaces.
5. A controlled test-build telemetry producer connects to that endpoint and sends one schema-1 JSON snapshot per line (UTF-8 JSON followed by LF).
6. Each valid line replaces the current frame. The connection may remain open for continuous updates; after disconnect, the receiver waits for another client.

The receiver accepts one client at a time, limits each frame to 2 MiB, validates through the existing schema-1 parser, and never reads another process's memory. Stop the service with **إيقاف Overlay**.

## Frame contract

Each line is one complete object defined in [SNAPSHOT_FORMAT.md](SNAPSHOT_FORMAT.md). Required values remain unchanged:

- Unity View and Projection matrices (16 finite floats each)
- normalized bottom-left viewport (4 floats)
- display width/height
- entities with 8 world-space XYZ corners each

The friend/enemy relationship field is intentionally not required. Use neutral labels such as `ENTITY_01` and states such as `ALIVE` / `DEAD` while validating spatial data.

## Producer contract

The telemetry producer must run inside the controlled test build or another authorized test harness that already owns the entity/camera data. It must serialize a coherent snapshot and connect to `127.0.0.1:47621`. This repository does not currently contain that in-game producer or a verified game-side callback; therefore the receiver is implemented, but a live game feed is not claimed until the test build sends real frames.

Do not forward raw pointers or process-memory addresses. Send only validated values in the schema above.

## Replay sender (Termux)

For transport testing, place newline-delimited schema-1 frames in a file and run:

```sh
python telemetry_stream_sender.py snapshots.jsonl --loop --hz 10
```

This verifies the socket and rendering pipeline using replay data; it is not a substitute for the test-build telemetry producer.
