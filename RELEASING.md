# Publishing a Homebrew update

The existing ClearMic repository also serves as a Homebrew tap. The cask is
`Casks/clearmic.rb`; it downloads a versioned release archive and checks SHA-256.
No extra repository or background updater is required. Users get later versions
with `brew update` and `brew upgrade --cask aresayyoo/clearmic/clearmic`.

For each new version:

1. Choose a new version; do not replace an existing release archive. Update
   `Info.plist` (version and build number) and `CMakeLists.txt` (project version).
   Add release notes under `releases/<version>.md`.
2. On Apple Silicon, run:

   ```sh
   ./scripts/build.sh
   python3 scripts/prepare-homebrew.py
   python3 scripts/prepare-homebrew.py --check
   ```

   The build runs tests and verifies the signed archive. Preparing the cask checks
   its bundle identifier, version and arm64 executable, then records the checksum
   of that exact ZIP. Preparing does not publish or change any system settings.
   Rebuilding the ZIP afterward requires preparing/reviewing its checksum again.
3. Commit and push the source, cask and release notes to `main`. Create a tag at
   that commit, push it, and publish the archive. For example, for 0.2.0:

   ```sh
   git tag -a v0.2.0 -m 'ClearMic 0.2.0'
   git push origin main v0.2.0
   gh release create v0.2.0 ClearMic.zip --repo AreSayYoo/ClearMic \
     --verify-tag --title 'ClearMic 0.2.0' --notes-file releases/0.2.0.md
   ```

4. Verify the public download matches the cask checksum. Test Homebrew metadata
   and fetching before reporting that the upgrade is available. Quit the running
   app before performing an actual upgrade. Ordinary upgrades preserve its
   preferences; a changed development signature may require microphone approval
   again. This release is locally ad-hoc signed, not Apple Developer ID signed
   or notarized. Homebrew does not change that trust status.

The initial cask supports Apple Silicon and macOS 13+. Supporting Intel requires
a matching Intel/universal build, release asset and cask architecture mapping.
BlackHole is installed separately; the cask never installs or changes audio
drivers, writes audio defaults, or launches ClearMic automatically.
