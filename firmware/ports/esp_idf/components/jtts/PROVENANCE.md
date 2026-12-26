# Japanese formant synthesis

Adapted from [ciniml/stackchan-idf](https://github.com/ciniml/stackchan-idf/tree/34ad86d375646e47e25594df9b9308fdca0512dc)
at revision `34ad86d375646e47e25594df9b9308fdca0512dc`.

Copyright 2026 Kenta IDA <fuga@fugafuga.org>. The original
[Boost Software License 1.0](LICENSE) and SPDX notices are retained.

- `main/utf8.hpp` supplies the UTF-8 decoder.
- `components/jtts/include/jtts` and `components/jtts/src` supply kana parsing,
  segment and prosody generation, formant tables and the V2 renderer.
- The local `src/jtts.cpp` combines the formant path from `jtts.cpp` with
  clause splitting from `hmm_chunk.cpp` and pauses from `clause_stream.cpp`.
  It delivers PCM directly to the speech component and reserves the pause
  together with its clause.

The port retains both voices at their original settings. It omits the other
synthesis engines, model loaders, subtitles and viseme events. No voice
models, third-party synthesis libraries or recordings are bundled here.
