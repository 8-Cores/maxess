#!/bin/sh
set -eu
if [ "$#" -lt 2 ]; then
  echo "usage: $0 libil2cpp.so global-metadata.dat [output.cs]" >&2
  exit 2
fi
BIN=${MAXESS_BIN:-./maxess}
OUT=${3:-./maxess-smoke-dump.cs}
LOG=$(mktemp)
trap 'rm -f "$LOG" "$OUT"' EXIT
"$BIN" "$1" "$2" "$OUT" >"$LOG"
grep -Eq 'Metadata XOR key: 0x[0-9a-f]{2}; version: 31' "$LOG"
grep -Eq 'MetadataRegistration: ELF VA 0x[0-9a-f]+' "$LOG"
grep -Eq 'CodeGenModules discovered: [1-9][0-9]*' "$LOG"
grep -Eq 'Methods with direct RVA: [1-9][0-9]*; zero/unresolved: [0-9]+; invalid: 0' "$LOG"
grep -q '// RVA:' "$OUT"
echo "smoke test passed"
cat "$LOG"
