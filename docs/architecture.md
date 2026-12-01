# Architecture and recovery strategy

maxess performs an offline reconstruction in four phases:

1. **Metadata decode** — test the 256 possible single-byte XOR masks. A candidate is accepted only when the decoded magic is `0xFAB11BAF`, the version is in the supported metadata family, and the header's offset/size pairs remain inside the file. The current backend then applies the v31 table layouts.
2. **ELF model** — parse ELF64 little-endian program headers and `DT_RELA`; retain relative relocations and map ELF virtual addresses through file-backed `PT_LOAD` ranges.
3. **Registration recovery** — scan aligned file-backed ELF locations for the `MetadataRegistration` count/pointer layout. Candidate structures must agree with Metadata-derived type-definition counts and contain valid relocated table arrays. CodeGenModule descriptors are discovered through relocated strings ending in `.dll`, then their method-pointer arrays are resolved.
4. **Method mapping and output** — for each MethodDefinition, use the lower 24 bits of its token as the 1-based index into its image's CodeGenModule method-pointer array. Nonzero pointers are accepted only when they land in an executable `PT_LOAD` segment. Their ELF virtual addresses are emitted as load-bias-relative RVAs.

## Deliberate constraints

- No runtime process or `dump.cs` input is required.
- No game-specific registration VA is hard-coded.
- The initial backend only implements Metadata v31 table layouts.
- A zero MethodPointers entry is not guessed; it remains unresolved.
- Runtime VA is omitted because ASLR changes the load bias.
- Full Il2CppType decoding, generic method inflation, property/event/parameter formatting, and byte-for-byte Zygisk output compatibility remain future work.
