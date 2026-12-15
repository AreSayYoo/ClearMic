#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
ARCHIVE="$ROOT/ClearMic.zip"
# Sign outside synced Documents: some file providers continuously restore
# FinderInfo metadata on .app directories, which codesign refuses to sign.
STAGING="$(mktemp -d "${TMPDIR:-/tmp}/clearmic-build.XXXXXX")"
trap 'rm -rf "$STAGING"' EXIT
APP="$STAGING/ClearMic.app"
export CLANG_MODULE_CACHE_PATH="$BUILD/module-cache"
export SWIFT_MODULECACHE_PATH="$BUILD/module-cache"
mkdir -p "$BUILD/module-cache" "$APP/Contents/MacOS" "$APP/Contents/Resources"
cmake -S "$ROOT" -B "$BUILD" -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0
cmake --build "$BUILD" --parallel
ctest --test-dir "$BUILD" --output-on-failure
xcrun swiftc -swift-version 5 -O -parse-as-library \
  -target "$(uname -m)-apple-macosx13.0" \
  -module-cache-path "$BUILD/module-cache" \
  -I "$ROOT/Sources/CClearMic/include" -L "$BUILD" \
  -lclearmic -lrnnoise -lc++ \
  -framework SwiftUI -framework AppKit -framework AVFoundation \
  -framework CoreAudio -framework AudioToolbox -framework CoreFoundation -framework Carbon \
  "$ROOT/Sources/ClearMic/"*.swift -o "$APP/Contents/MacOS/ClearMic"
cp "$ROOT/Info.plist" "$APP/Contents/Info.plist"
cp "$ROOT/ThirdParty/rnnoise/COPYING" "$APP/Contents/Resources/RNNoise-LICENSE.txt"
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$APP/Contents/Resources/THIRD_PARTY_NOTICES.md"
# Files in a synced Documents folder may inherit Finder metadata. Remove only
# signing-incompatible metadata from this generated app, never source files.
xattr -cr "$APP"
codesign --force --sign - --identifier com.local.clearmic "$APP"
codesign --verify --strict "$APP"
# Keep the signed bundle in a ZIP: file providers may add FinderInfo to any
# unarchived .app in this synced output folder after verification has finished.
ditto -c -k --keepParent --norsrc --noextattr "$APP" "$ARCHIVE"
mkdir "$STAGING/unpacked"
ditto -x -k "$ARCHIVE" "$STAGING/unpacked"
codesign --verify --strict "$STAGING/unpacked/ClearMic.app"
echo "Built signed app archive: $ARCHIVE"
echo 'Open with: ./scripts/run.sh'
