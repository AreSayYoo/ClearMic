cask "clearmic" do
  version "0.2.0"
  sha256 "ade30c81db9dd36459377e88196540dceca8639771186ddda46621df0793ae8a"

  url "https://github.com/AreSayYoo/ClearMic/releases/download/v#{version}/ClearMic.zip"
  name "ClearMic"
  desc "Local microphone noise suppression with RNNoise and BlackHole"
  homepage "https://github.com/AreSayYoo/ClearMic"

  depends_on arch: :arm64
  depends_on macos: :ventura

  app "ClearMic.app"
end
