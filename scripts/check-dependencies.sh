#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FAILED=0
echo 'Required build tools:'
for TOOL in cmake make codesign xcrun; do
  if command -v "$TOOL" >/dev/null; then command -v "$TOOL"; else echo "Missing: $TOOL"; FAILED=1; fi
done
if xcode-select -p && xcrun --find swiftc && xcrun --find clang++; then :; else FAILED=1; fi
echo 'Optional upstream build tools (not needed by the bundled CMake build):'
for TOOL in autoconf automake glibtool pkg-config; do
  command -v "$TOOL" || true
done
if [[ -d /Library/Audio/Plug-Ins/HAL/BlackHole2ch.driver ]]; then
  echo 'BlackHole 2ch driver bundle is installed. Runtime device visibility must still be checked.'
else
  echo 'BlackHole 2ch driver not found at its usual path. Install it before routing audio.'
fi
if [[ -f "$ROOT/ThirdParty/rnnoise/src/rnn_data.c" ]]; then
  echo 'Bundled RNNoise source/model present; no runtime download needed.'
else
  echo 'Missing RNNoise source/model.'; FAILED=1
fi
if [[ -x "$ROOT/build/clearmic-probe" ]]; then "$ROOT/build/clearmic-probe"; fi
exit "$FAILED"
