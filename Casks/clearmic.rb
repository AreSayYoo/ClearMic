cask "clearmic" do
  version "0.4.0"
  sha256 "0baa4d328b78838cd7f606ac9d0f82c822bfccdbd67f60e0a70c086ba5ee4398"

  url "https://github.com/AreSayYoo/ClearMic/releases/download/v#{version}/ClearMic.zip"
  name "ClearMic"
  desc "Local microphone noise suppression with RNNoise and BlackHole"
  homepage "https://github.com/AreSayYoo/ClearMic"

  depends_on arch: :arm64
  depends_on macos: :ventura

  app "ClearMic.app"
end
