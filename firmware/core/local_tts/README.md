# Common native local speech bridge

This portable C ABI wraps the synchronous synthesis primitives of Kome and Mame
v1.1.0. It does not own speaker, model storage, or a FreeRTOS task. The caller
must keep model memory alive until destroy, serialize creation and destruction,
and join the speech worker and stop caller before destroy. An engine supports
one active synchronous speak operation. The worker must not be a UI or XS task.
Do not use the engines' independent I2S players.

Pinned upstream versions:
- kome-tts-esp32: d08fa19898bac3d92df76974d68d7bb43ef6975a
- mame-tts-esp32: 0c93908db4c469c40ec31a9aa20f7d1a90e52ec8

The caller supplies voice and Japanese reading blobs from their matching
upstream version. Optional English blob is words.bin for Kome and english.bin
for Mame; the formats are distinct. The upstream engine validates its own
models. No models or model licenses are copied by this change.

The host-independent mock test uses the actual upstream headers and stub
implementations, not the upstream synthesis algorithms. Download only both
headers from their pinned revisions into a temporary directory; do not install
or fetch SDK dependencies for this test. From this directory, run:

    g++ -std=c++17 -Wall -Wextra -Werror -I /path/to/headers local_tts.cpp tests/local_tts_test.cpp -o /tmp/local-tts-test
    /tmp/local-tts-test

The opt-in ESP-IDF component and both language adapters are included below.
For a real Linux PC smoke test (not a CoreS3 performance comparison), clone both
small pinned upstream checkouts, verify their revisions and models/SHA256SUMS.txt,
and build only their static library targets:

    cmake -S /path/kome -B /tmp/kome-build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build /tmp/kome-build --target kome_tts -j 1
    cmake -S /path/mame -B /tmp/mame-build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build /tmp/mame-build --target mame_tts -j 1
    g++ -std=c++17 -O2 -Wall -Wextra -Werror -I /path/kome/src -I /path/mame/src local_tts.cpp tests/local_tts_real_test.cpp /tmp/kome-build/libkome_tts.a /tmp/mame-build/libmame_tts.a -o /tmp/local-tts-real-test
    /tmp/local-tts-real-test /path/kome/models /path/mame/models

The real test compares the actual byte content of both reading-model files, then
synthesizes four common utterances using three profiles. It asserts nonempty,
nonzero PCM and equality of callback and vendor sample counts. Its CSV records
timing, sample count, reported peak engine memory and PCM hash.
The shared reading model at the pinned revisions has SHA-256
b2e9f8dc40592dbf43c9857792a651c7f029acb1b11437a34b046595280f6da2.
Linux is needed because the upstream PC allocator uses posix_memalign, which
is not available in the MinGW environment used for the mock test.
## CoreS3 trial: opt-in integration

A shared native worker runs synthesis outside XS and WASM tick. It copies PCM
to a bounded 8,192-sample SPSC ring allocated in PSRAM. A stopped consumer has
a 2-second bounded backpressure wait; a callback observes the 30-second
speech deadline. Cancellation and detach do not block GC/UI. The engine
lease is retained until worker exit and ring ownership release. A vendor
function that never returns before its first callback still cannot be
safely killed; the deadline is not a proof of complete liveness.

The JavaScript Host uses the native XS adapter plus the shared provider
contract and playSpeech speaker lease. Opt-in preference values are "kome-min",
"kome" or "mame"; singing is directed to the existing StackchanVoice engine.
The model-capable CoreS3 candidate now selects Kome min by default; ordinary
non-model Host builds and saved preferences are unchanged. C++ MODs can also use the low-level
stackchan::voice::LocalSpeech SDK class (start/poll/close), where pending is
distinct from EOF. It yields between polls and does not invoke synthesis on
the WASM tick. The SDK TTS adapter uses `deviceBusy` to represent pending PCM in the
existing read contract; cascaded playback maps it to SC_BUSY and does not
advance EOF.
A MOD should acquire the existing speaker and use a timer to poll chunks,
write each nonempty chunk, and drain before releasing. On cancellation,
close the speech stream and release the speaker normally.

Build-only commands, after confirming disk and RAM availability. Obtain
the pinned clean small upstream checkouts, with directory names
kome-tts-esp32 and mame-tts-esp32 (IDF component names). Use a separate
worktree/build directory and reuse the installed SDK:

    export STACKCHAN_KOME_ROOT=/absolute/path/kome-tts-esp32
    export STACKCHAN_MAME_ROOT=/absolute/path/mame-tts-esp32

Native benchmark app, without Wi-Fi, screen, camera, speaker or actuator
control and without application data/partition writes:

    cd firmware/core/local_tts/diagnostic
    idf.py -DSTACKCHAN_KOME_ROOT="$STACKCHAN_KOME_ROOT" -DSTACKCHAN_MAME_ROOT="$STACKCHAN_MAME_ROOT" build
    idf.py size

The benchmark runs 3 profiles × 4 smoke sentences × 11 repeats, rotates the
profile order, and prints raw inference+ring first PCM/time/heap metrics
at 24 kHz. It does not measure actual audible DMA onset, playback quality,
UI frame timing, or full Host heap. The partition table is a build budget
only: NEVER flash it over an existing device. Confirm actual partition table,
app image size, serial identity, ownership, disabled servo power, and
approved flashing plan first. The full 15-sentence corpus and both actual
Host playback paths are additional acceptance work.

C++ Host trial with the existing prepared firmware dependencies:

    cd firmware/ports/esp_idf
    idf.py -DSTACKCHAN_ENABLE_LOCAL_TTS=ON -DSTACKCHAN_KOME_ROOT="$STACKCHAN_KOME_ROOT" -DSTACKCHAN_MAME_ROOT="$STACKCHAN_MAME_ROOT" build
    idf.py size

The trial option is OFF by default. Never overwrite factory 4 MiB without
verifying the resulting image fits. The component uses a single reading
model reference; verify the linker map does not retain duplicate unused
model sections. Full Host builds require the existing prepared caches,
not duplicated SDKs. The trial cannot justify copying the upstream models
into public firmware until license/NOTICE requirements and distribution
policy have been reviewed.

Moddable Host trial via repository build wrapper:

    cd firmware/ports/moddable
    npm run build:local-tts-trial

The wrapper links pinned components and a generated include into this
worktree's own output, leaving the shared ESP-IDF/Moddable SDK unchanged.
Use WSL for this target and a clean/isolated build output. The trial build
and existing standard image must never share intermediate output. The
optional manifest does not alter flash partitions. Verify final image sizes
against the live device, and compare full existing build capabilities.

## Host-independent verification

With the two real PC static libraries already built above, run:

    g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I /path/kome/src -I /path/mame/src local_tts.cpp local_tts_stream.cpp tests/local_tts_stream_test.cpp /tmp/kome-build/libkome_tts.a /tmp/mame-build/libmame_tts.a -o /tmp/local-stream-test
    /tmp/local-stream-test /path/kome/models /path/mame/models

    g++ -std=c++17 -O2 -Wall -Wextra -Werror -Wno-attributes -pthread -I /path/kome/src -I /path/mame/src -I ../../abi/include -I ../../sdk/core/include -I ../../sdk/providers/include local_tts.cpp local_tts_stream.cpp local_tts_models.cpp local_speech_host.cpp tests/local_speech_host_test.cpp /tmp/kome-build/libkome_tts.a /tmp/mame-build/libmame_tts.a -o /tmp/local-host-test
    /tmp/local-host-test

For JavaScript, with an already-installed TypeScript compiler, run
node --test firmware/ports/moddable/host/modules/voice/local-tts/tests/local-model-tts.test.mjs
from repository root (TSC_JS may explicitly select an existing local
TypeScript compiler JS entrypoint). It compiles only the adapter and
relevant existing voice helpers and mocks the native synthesis entrypoint.

Checked: native C++ smoke, real-model stream worker (both engines), 3
C++ SDK/host-call presets with real-model PCM, TypeScript strict compile
and Node mock behavioral test, XS C binding syntax using installed SDK
headers, and per-worktree component-link preflight generated by the
actual wrapper helper. The standalone diagnostic has been built and tested on CoreS3 (see below).
At the initial source-only checkpoint neither full Host had been built or
physically accepted. The subsequent Moddable model-enabled Host was linked
and explicit public API playback passed 45/45 utterances and 3/3 cancellation
checks on CoreS3. That diagnostic did not exercise ordinary say or sing.

## Integration trial acceptance (2027-01-01)

Kome min is the candidate after the owner's listening check. The CoreS3
model-enabled manifest sets the candidate ordinary `tts.type` default to
`kome-min`. MOD configuration and explicitly saved NVS selections take precedence
without rewriting the user's preferences. Other regular Host builds keep their
existing default and unsupported saved model selections use the existing
StackchanVoice fallback. The selectable `tts.type` values are
`kome-min`, `kome`, and `mame`. Both ports continue to support their existing
speech engines, and Moddable `koe`/sing playback keeps StackchanVoice and its
saved speed/voice settings. The existing speaker leases, PCM output level and
completion notifications remain the owner of playback. The local engines never
open their independent speaker or microphone drivers.

C++ MODs should use `AudioLease::startSay`, which retains an output lease on
the existing audio worker while the shared native synthesis worker provides
PCM. The synchronous legacy `say` retains synchronous completion semantics;
it must not be called from a latency-sensitive tick. In a custom cascaded MOD,
include `stackchan/local_speech_tts.hpp`, construct `LocalSpeechTTS` with the
chosen preset, and pass it as the `TTS&`. `readReply` returning `SC_BUSY` means
pending PCM: poll again on a later tick, not EOF. Only 0 after sealing enters
drain. Caller cancellation closes the stream without joining the inference
task. If the vendor gets stuck before a callback, the caller's 35-second
read deadline stops playback, but the single native lease remains unavailable
until that worker actually exits. This avoids unsafe task deletion.

Moddable MODs can call `context.conversation.LocalModelTTS?.create()` and use
the returned TTS in `CascadedConversation`; the explicit new factory defaults
to Kome min, and accepts `preset` and `voice`. It is lifecycle-scoped and fails
rather than silently substituting an unavailable model. Standalone text
playback uses the configured preset and speed; normal audio gain remains the
shared speaker's responsibility.

CoreS3 standalone diagnostic (not full Host): 132/132 successful rows on a
CoreS3 using QUAD/80 MHz PSRAM, three presets, four texts, eleven repeats.
24 kHz PCM, first ring PCM median and median RTF: Kome min 160 ms / 0.425;
Kome standard 230 ms / 0.594; Mame 340 ms / 0.805. Lowest sampled free internal
heap was 210823/155479/119579 bytes respectively. Nine original on-device PCM
WAVs exported with per-clip CRC32 and sample count verification; no physical
speaker output or display workload was tested. The owner accepted the sound
quality of the listening samples. These do not establish full-Host capacity,
DMA first output, rendering FPS, WebRTC or physical speaker behavior.

### Redistribution gate

The pinned downstream repositories have Apache-2.0 `LICENSE` and `NOTICE`
files. Their notices identify the exact upstream Kome/Mame model bytes,
trained derivative voice-model lineage (Chibi-TTS and synthetic Irodori-TTS
training speech), shared reading model, IPA dictionary, Unicode and English
resources. Mame additionally includes CMUdict-derived model information.
Retain the complete upstream `LICENSE`, `NOTICE` and `LICENSES/` contents in
any distributed firmware package; those are upstream's stated attributions,
not a guarantee of all underlying model/data rights. Confirm the upstream
model distribution policy and include these notices in the release generator
before enabling the engines in a public standard binary. This source-only
trial does not vendor the models or publish an integrated binary.

### Remaining hardware and distribution gate before releasing the new default

- Build both Host variants with pinned models, proper dependencies and
  distinct build outputs. Check the final app and map against the actual
  factory partition and model size, no modification of a device's partition
  table. Keep existing language/singing resources and capabilities.
- Test speaker onset/drain, PCM metering and mouth closure, rendering FPS and
  Wi-Fi/WebRTC, successive turns, interrupt/reopen, competing conversations,
  cancellation and heap recovery (including 100 utterances). Run the 15-text
  corpus for Japanese kanji, numbers, times and mixed English. First ring PCM
  is not first physical sound. The model-enabled source default is a candidate only; check its normal speech
  and singing using `diagnostic/standard-api-mod`. Do not release the general
  standard binary before these checks and redistribution notice integration.
