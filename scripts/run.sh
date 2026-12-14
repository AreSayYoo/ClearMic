#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ARCHIVE="$ROOT/ClearMic.zip"
if [[ ! -f "$ARCHIVE" ]]; then "$ROOT/scripts/build.sh"; fi
# Use a stable, per-user temporary location outside synced Documents so Finder
# metadata cannot invalidate the signed bundle. Quit ClearMic before rebuilding.
RUNTIME="${TMPDIR:-/tmp}/com.local.clearmic-${UID}"
if [[ -L "$RUNTIME" ]]; then echo 'Refusing a symbolic link as the app staging directory.' >&2; exit 1; fi
mkdir -p "$RUNTIME"
ditto -x -k "$ARCHIVE" "$RUNTIME"
APP="$RUNTIME/ClearMic.app"
codesign --verify --strict "$APP"
open "$APP"
