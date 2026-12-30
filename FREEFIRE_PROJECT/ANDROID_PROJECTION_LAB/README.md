# FFTH Driver Integrity Validator

Android application that runs a small native C driver self-test through `su`.

## What it validates

1. Opens the existing `/dev/phmeop` device.
2. Calls `OP_MODULE_BASE` (`0x803`) for `libc.so` in the helper's own process.
3. Calls `OP_READ_MEM` (`0x801`) to read a fixed 16-byte sentinel from the helper's own address space.
4. Requires the ioctl return value to equal the exact requested byte count and compares every returned byte.
5. Exercises a three-stage root → node → leaf pointer chain in helper-owned memory; every stage is read separately and validated before following the next pointer.
6. Reports the address, requested size, return value, and errno for a failed exact read.

**Scope:** the helper only reads its own process memory. It does not discover or attach to Free Fire, read another process, inspect replication/player records, or draw an in-game overlay. This isolates and verifies driver transport and exact-read behavior before any separate data-validation work.

## Device requirements

- Android 6.0+; ARMv7 or ARM64.
- Root manager granting the app's `su` request.
- The existing `/dev/phmeop` driver node and matching ioctl ABI.
- Driver permissions/SELinux policy must permit the root helper to open the device.

## Build

The app uses JDK 17, Gradle 8.9, Android SDK 35, NDK 27.0.12077973, and CMake 3.22.1.

```sh
gradle --no-daemon assembleDebug
```

The native helper is built for `armeabi-v7a` and `arm64-v8a`, packaged in the APK's native-library directory, and invoked through `su -c`.

## Output contract

A successful run ends with `TEST_STATUS,PASS,scope=self_process_only`.

A failure identifies the stage and, for read failures, includes address, requested byte count, ioctl return, and errno. A successful self-test confirms only the driver path exercised by this helper; it does not validate any game-specific pointer chain or semantic field.