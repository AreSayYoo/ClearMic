cask "clearmic" do
  version "0.3.0"
  sha256 "9a4c117f10786fbc11f9bf7c0c111f3ab843cecdcc8c30067b88cc1243169c81"

  url "https://github.com/AreSayYoo/ClearMic/releases/download/v#{version}/ClearMic.zip"
  name "ClearMic"
  desc "Local microphone noise suppression with RNNoise and BlackHole"
  homepage "https://github.com/AreSayYoo/ClearMic"

  depends_on arch: :arm64
  depends_on macos: :ventura

  app "ClearMic.app"
end
