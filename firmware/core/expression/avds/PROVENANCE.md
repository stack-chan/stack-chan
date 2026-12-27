# Native AVDS engine provenance

`avds-engine.c` and `avds-engine.h` adapt the decoder, VM, opcodes and numeric semantics of **ciniml/stackchan-idf** at commit **419385ef1b875137140085bd50d34dee331f30c2**:

- `components/avatar_vm/decoder.cpp`
- `components/avatar_vm/vm.cpp`
- `components/avatar_vm/include/avatar_vm/bytecode.hpp`

Reference: https://github.com/ciniml/stackchan-idf/tree/419385ef1b875137140085bd50d34dee331f30c2/components/avatar_vm

Copyright **2026 Kenta IDA <fuga@fugafuga.org>**. These adaptation files are **BSL-1.0**, with the full license in `LICENSE-BSL-1.0`. They are not relicensed under the target repository's Apache license. Changes include a portable C representation, immutable bounded decoding, control-flow validation, fixed runtime storage, finite/range checks, execution/drawing budgets and atomic command publication.

AVDS version 1 is pinned to this commit's context IDs 0..40, including mouth_form and accessories. Later or earlier files sharing that version are not automatically compatible. Existing compiler/preset hashes and the target develop base are recorded in the MOD's `vendor/PROVENANCE.json`. The native work begins at target PR725 head `55d7785cedbb2cc386952850051db679b20c395f`.

`native.c`, `native.js`, `avds-render.c`, `avds-render.h`, and `manifest.json` are new **Apache-2.0** integration code. They call the normal Moddable SDK 9.5.0 Piu/Poco/FreeType APIs; SDK sources remain under their existing licenses. Fixed circle geometry uses four cubic Bezier arcs and is verified against Piu's prior CanvasPath raster output. Production native code does not include the PC compiler or JS VM.

Strict absolute group clipping and old/new visible damage planning begin at PR725 head `97197c362feacd8165158f62da6e917c726ce83d`. This deliberately changes the earlier group-hint rendering contract while retaining the VM's numerical semantics. Original pinned presets are retained under `tests/upstream-presets`; `tests/historical-face.js` is the unchanged Apache-2.0 JS/Piu renderer from that PR head, used only to demonstrate the compatibility difference and preserve preset appearance.

The RGB565 raster path uses FreeType 2.14.3. Portions of this software are copyright © 2026 The FreeType Project (www.freetype.org). All rights reserved. ESP-IDF and Linux build the standalone smooth rasterizer from [the pinned FreeType source](https://github.com/freetype/freetype/tree/0a0221a1347e2f1e07c395263540026e9a0aa7c7) under the [FreeType License](vendor/freetype/FTL.TXT). The three source files come from `src/smooth/{ftgrays.c,ftgrays.h}` and `include/freetype/ftimage.h`. The local change to `ftgrays.c` lets the caller supply the 4096-byte cell pool for each avatar. XS uses the FreeType rasterizer already linked by Commodetto. Coverage is composited into the caller's RGB565 band with the same five-bit alpha rounding as Poco.

The standalone rasterizer reads curve tags through an unsigned byte pointer to match `FT_Outline.tags` on ESP-IDF.
