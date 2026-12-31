# Live reader JSONL handoff

## Purpose

`th_live_reader_jsonl_probe.c` is the first continuous acquisition stage for the Android projection lab. It reuses the exact driver, process-discovery, module-resolution, replication-dictionary, Transform, and camera-reading routines from the established manual W2S probe.

It is **not** yet the Android overlay integration and it does **not** claim valid player boxes. Its output is a stream of diagnostic samples.

## Build and run in Termux

Assuming the repository is checked out at `$HOME/8-Cores/maxess`:

```sh
mkdir -p "$HOME/ffth_camera"
clang -std=c11 -O2 -Wall -Wextra -Wpedantic \
  "$HOME/8-Cores/maxess/FREEFIRE_PROJECT/TEST_BLOCKS/th_live_reader_jsonl_probe.c" \
  -o "$HOME/ffth_camera/th_live_reader_jsonl_probe" -lm
su -c "$HOME/ffth_camera/th_live_reader_jsonl_probe"
```

The process emits one JSON object per line, approximately four times per second. Stop it with Ctrl+C.

## JSONL contract

Successful sample fields:
- `ok`, `pid`, `camera`, `dictionary_count`
- `view[16]`, `projection[16]`
- `viewport[4]`, `display[2]`
- `view_dirty`, `projection_dirty`
- `entities[]`: `dictionary_index`, `xyz[3]`, `parent_index`
- `xyz_semantics = "UNCOMPOSED_CANDIDATE_A"`

Failure records use `ok:false` and a short `error` code. Diagnostic messages from the driver/module lookup go to stderr; stdout remains machine-readable JSONL.

## Evidence boundary

- The helper re-resolves PID and module bases each sample; it does not cache addresses across process restarts.
- Entity XYZ is still the uncomposed Candidate-A record position. The parent index is included as raw context, not interpreted as a world-space guarantee.
- Camera matrices are raw cache reads. Dirty flags are reported but not treated as proof of freshness.
- No eight-corner geometry is fabricated. No box is drawn by this helper.
- The helper is read-only: no engine calls, writes, hooks, or patches.

## Next integration

The Android foreground service should launch this binary with root privileges using a child-process pipe, consume stdout line-by-line, validate every JSON record, and update its renderer on the UI thread. Do not add a network socket or external telemetry producer. Keep the existing offline snapshot mode available as a separate test path.
