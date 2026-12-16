# maxess

**maxess** is an experimental, C-first offline IL2CPP metadata/ELF inspection tool. It reconstructs useful parts of an IL2CPP dump from `libil2cpp.so` and `global-metadata.dat` without starting the target process.

## Current C backend (v1)

- Detects a single-byte XOR key by validating decoded metadata magic (`0xFAB11BAF`), version, and header table ranges.
- Parses ELF64 little-endian program headers and `DT_RELA` relative relocations.
- Maps ELF virtual addresses to file offsets through file-backed `PT_LOAD` segments.
- Discovers `MetadataRegistration` by matching metadata-derived table counts and validating relocated table pointers; no game-specific address is hard-coded.
- Discovers CodeGenModule descriptors from relocated strings ending in `.dll`.
- Resolves direct method pointers using `MethodDef.token & 0x00ffffff` and validates non-zero pointers against executable load segments.
- Emits a structural C#-style dump with method RVAs and field-offset annotations.

## Build

```sh
make
```

## Usage

```sh
./maxess libil2cpp.so global-metadata.dat [dump.cs]
```

The tool does not read an existing `dump.cs` as an input. Use a trusted dump only as a separate validation reference.

## Current limitations

This is an early C backend, **not yet a byte-for-byte ZygiskDumper formatter or a complete Il2CppDumper replacement**. The current parser implements Metadata v31 table layouts only. It emits raw type indices rather than fully decoding every `Il2CppType`, generic instantiation, property, event, parameter, and method signature. Zero static method pointers remain unresolved; some may require generic/runtime resolution. Runtime VA is omitted because it depends on ASLR/load bias.

The implementation expects ELF64 little-endian and currently recognizes relative relocation types used by common Android targets (AArch64, x86-64, RISC-V). Validate recovered offsets and RVAs against the exact binary build before runtime use.

See [architecture notes](docs/architecture.md) and [smoke test](tests/smoke.sh).
