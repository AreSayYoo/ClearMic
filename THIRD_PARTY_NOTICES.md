# Third-party notices

ClearMic vendors Xiph/Mozilla RNNoise v0.1, commit
`cdf196b1e9de2f8ff1003328ebf9a4316477429d`, including its trained model.
Source: https://github.com/xiph/rnnoise/tree/cdf196b1e9de2f8ff1003328ebf9a4316477429d

RNNoise is distributed under its BSD-style license. The full license is in
ThirdParty/rnnoise/COPYING and retained source-file notices. A copy is included
in the app bundle as Resources/RNNoise-LICENSE.txt.

This deliberately pinned baseline has its model in source and needs no model
download or network connection at build time or runtime. It is an older model;
upgrading RNNoise and evaluating newer models is future work.

BlackHole is installed separately, is not bundled, and is not linked into this
app. Its source and licensing are at https://github.com/ExistentialAudio/BlackHole.
