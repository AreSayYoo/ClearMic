#!/usr/bin/env python3
"""Prepare/check the cask for the existing signed archive; never publish remotely."""
import argparse
import hashlib
from pathlib import Path
import plistlib
import struct
import zipfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true", help="verify without modifying the cask")
args = parser.parse_args()
root = Path(__file__).resolve().parent.parent
archive = root / "ClearMic.zip"
version = plistlib.loads((root / "Info.plist").read_bytes())["CFBundleShortVersionString"]
with zipfile.ZipFile(archive) as bundle:
    info = plistlib.loads(bundle.read("ClearMic.app/Contents/Info.plist"))
    if info["CFBundleShortVersionString"] != version:
        raise SystemExit("Archive version differs from Info.plist. Build the new version first.")
    if info["CFBundleIdentifier"] != "com.local.clearmic":
        raise SystemExit("Unexpected bundle identifier.")
    header = bundle.read("ClearMic.app/Contents/MacOS/ClearMic")[:8]
    if struct.unpack("<II", header) != (0xFEEDFACF, 0x0100000C):
        raise SystemExit("This cask currently supports arm64 only. Build on Apple Silicon.")
checksum = hashlib.sha256(archive.read_bytes()).hexdigest()
content = f'''cask "clearmic" do
  version "{version}"
  sha256 "{checksum}"

  url "https://github.com/AreSayYoo/ClearMic/releases/download/v#{{version}}/ClearMic.zip"
  name "ClearMic"
  desc "Local microphone noise suppression with RNNoise and BlackHole"
  homepage "https://github.com/AreSayYoo/ClearMic"

  depends_on arch: :arm64
  depends_on macos: :ventura

  app "ClearMic.app"
end
'''
cask = root / "Casks" / "clearmic.rb"
if args.check:
    if not cask.exists() or cask.read_text() != content:
        raise SystemExit("Cask does not match the signed archive. Run scripts/prepare-homebrew.py.")
    print(f"Verified cask {version}, arm64, SHA-256 {checksum}")
else:
    cask.parent.mkdir(exist_ok=True)
    cask.write_text(content)
    print(f"Prepared {cask.relative_to(root)} for {version}. Review and commit before publishing.")
