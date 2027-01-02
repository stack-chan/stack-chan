# Offline Kome and Mame TTS on CoreS3

The model-enabled CoreS3 developer builds share one native TTS worker and
three presets: `kome-min`, `kome`, and `mame`. They synthesize Japanese
text locally, including kanji and numbers, into 24 kHz mono PCM. The existing
speaker owns gain, playback, lip sync, and completion. Neither engine owns a
microphone or speaker device.

The portable worker exposes one typed polling result (pending, samples, end,
or error). The shared ESP-IDF component supplies task scheduling, time, and
PSRAM allocation to both ports. Only their adapters translate results to the
existing Wasm or XS ABI; neither owns a second worker.

## Prepare dependencies once

`model_pack/catalog.json` pins the two upstream C++ ports and six model files
by Git revision, byte count and SHA-256. Reuse existing clean source checkouts
or explicitly prepare the missing ones in a shared cache:

```sh
python3 firmware/core/local_tts/model_pack/model_pack.py prepare-sources --cache ~/.cache/stackchan/local-tts
export STACKCHAN_KOME_ROOT="$HOME/.cache/stackchan/local-tts/kome-tts-esp32"
export STACKCHAN_MAME_ROOT="$HOME/.cache/stackchan/local-tts/mame-tts-esp32"
```

The preparation command fetches only absent pinned checkouts. It refuses a
modified or wrong revision rather than overwriting it. Both firmware builds
verify the same roots and model hashes, and copy their full license notices
into generated output. They do not fetch these dependencies. An offline build
can use already provisioned local roots. Use component-named directories or
symlinks for ESP-IDF, as shown above.

## Local developer builds

Use a separate worktree/build directory and the existing SDK. The C++ Host
has a 4 MiB factory budget, so it reads the verified model pack from SD rather
than embedding it. Provision the pack with [model_pack/README.md](model_pack/README.md).

```sh
cd firmware/ports/esp_idf
idf.py -DSTACKCHAN_ENABLE_LOCAL_TTS=ON \
  -DSTACKCHAN_KOME_ROOT="$STACKCHAN_KOME_ROOT" \
  -DSTACKCHAN_MAME_ROOT="$STACKCHAN_MAME_ROOT" build
idf.py size
```

The Moddable CoreS3 model-enabled Host embeds the models in its larger factory
partition. Use WSL and the pinned SDK:

```sh
cd firmware/ports/moddable
npm run build:local-tts-trial
```

Both commands build only. Verify the actual image and target factory partition
before any device write. Do not repartition a device to fit a binary.

## Use from a MOD

An unset TTS provider retains the existing FormantTTS on C++ and board
StackchanVoice default on Moddable, even in model-enabled developer builds.
Select `tts.type=kome-min`, `kome`, or `mame` explicitly through preferences
or, on Moddable, MOD configuration. Saved settings take priority and are not
rewritten. Existing non-model builds retain their prior provider. Both ordinary
model speech and explicit PCM streaming now use the same bounded worker. Kome, Mame and Kome-min remain experimental opt-in providers. The standard speaker renderer falls back to the existing
offline renderer if the needed SD
pack is unavailable, only before PCM is submitted. Explicit provider calls
report unavailability rather than silently playing a different engine.

- Ordinary Moddable `context.audio.say(text)` uses the selected provider;
  `context.audio.sing(koe)` continues to use the existing StackchanVoice
  engine and saved voice/speed. `context.conversation.LocalModelTTS?.create({preset})`
  is the explicit streaming TTS provider.
- C++ `ctx.audio.acquire(AudioChannel::speech)` and `startSay(text)`
  use the ordinary selected renderer and asynchronous completion event. For a
  custom streaming pipeline use `stackchan::voice::LocalSpeechTTS` or the
  low-level `LocalSpeech` from `stackchan/local_speech.hpp`. Before starting
  a local model for playback on CoreS3, acquire the raw speaker lease and call
  `ctx.audio.speaker.runtime.preparePlayback(24000)`. This reserves speaker
  DMA and worker resources before the model allocates its inference workspace,
  without submitting any PCM. Check the returned status; abort the lease on
  failure. Older Hosts may return `SC_UNAVAILABLE` for this additive ABI 1
  operation; do not attempt model playback on an incompatible Host. For other
  PCM destinations, no speaker lease or preparation is required. Standard
  `startSay` also prepares before synthesis and retains one logical speaker
  lease until the enclosing job completes or aborts. Poll pending
  PCM on a timer, not a blocking MOD event. `SC_BUSY` means pending, not EOF.
  Drain the speaker on successful completion; release the stream and speaker
  on failure or cancellation. For a WASM module, construct these nontrivial
  resource owners during its lifecycle, following existing SDK ownership examples,
  rather than as globals requiring C++ static destructor registration.

Every model speech path uses one bounded 8,192-sample (16 KiB, 341 ms at
24 kHz) PSRAM ring, with no whole-utterance PCM allocation. A callback can
publish progressively if its samples exceed available space. Only the first
speaker poll of C++ standard speech uses an experimental 4,096-sample
watermark in that same ring; short completed utterances may start earlier.
The existing speaker queue has its own 40 ms speech budget and physical DMA
reservation. After the first poll, consume available chunks immediately. The
watermark does not increase memory allocation or promise uninterrupted
speech if production is persistently slower than playback.

Explicit streaming uses the existing 2,048-byte UTF-8-safe native limit.
Standard speech rejects inputs over 4,096 bytes and conservatively splits
accepted inputs at up to 128 bytes on a sentence/phrase boundary when possible,
without truncation. This bounds input latency while
segment lengths and SD load time are measured; it is not a PCM-buffer limit.
Within one standard utterance, all segments share one verified model
owner, engine, PCM ring and speaker lease. The next utterance loads again;
no persistent cache. Measure inter-segment gaps even with one owner. The standard speaker fails immediately on a
terminal producer error; low-level streams retain their legacy drain-before-
error semantics and typed poll/ABI mapping. Fallback to Formant is permitted only for an
unavailable model before any PCM is submitted; a later error/cancellation
stops playback rather than repeating partial speech or starting another engine.


The shared worker uses an atomic single-producer/single-consumer transfer
relation. Compile-time checks exhaust valid transfers for a small ring,
including unsigned counter wrap, and check both ownership-release orders.
Runtime tests exercise the actual ring, prefill before completion, short
terminal success, failure with queued samples, stall, cancellation and
late worker release. These contracts bound memory, not vendor liveness.

Each synthesis segment has a 30-second active work budget, including setup
for the first segment and teardown for the last. Each utterance has a
60-second output limit (1,440,000 PCM samples), a two-second ring-full
no-progress deadline, a 35-second consumer producer-progress deadline, and
a derived 95-second wall limit. Only actual consumer advancement
confirms a preceding measured backpressure sleep as legitimate pacing; that
time is deducted from active work. A terminal stall is not deducted. This
permits normal real-time draining of more than 30 seconds without increasing
the active deadline indefinitely. Output-limit errors are explicit; the
standard speaker stops after any partial playback. Actual interleaved
31-second playback-clock and output-limit sample ledgers exercise these
contracts without increasing memory. At PCM callback and model-initialization boundaries the
worker sleeps for one scheduler tick when it has not yielded for 250 ms.
A ring-full wait already yields, so it does not incur an extra cooperative
delay. This gives the idle task CPU time without resetting or disabling the
watchdog. The consumer can stop waiting after its existing deadline; a vendor
call that does not return or offer a checkpoint is not safely killable.
The consumer can cancel and detach without joining the worker. The exclusive
lease and model memory remain owned through worker exit and engine destruction.
These are bounded handoff contracts,
not a complete proof of native liveness.

## Verification and distribution

Run the offline checks without downloading model dependencies:

```sh
python3 -B firmware/core/local_tts/tests/run_offline_tests.py
cd firmware/ports/moddable
npm run test:unit
```

For real-model native integration, explicitly supply the same already-prepared
source roots. This builds two native libraries once in a temporary directory
with one job, creates a private verified SD-pack fixture, and checks the vendor
adapter, SD integrity, actual worker, C++ MOD ABI, cascaded provider and standard
renderer. It requires a native C++20 compiler, CMake and OpenSSL development
headers. It downloads no dependencies and is not part of ordinary CI.

```sh
python3 -B firmware/core/local_tts/tests/run_offline_tests.py --with-models \
  "$STACKCHAN_KOME_ROOT" "$STACKCHAN_MAME_ROOT"
```

Current CoreS3 acceptance is limited to developer use. The prior matched
Formant/Kome-min comparison measured short/long standard first-PCM times
of 0.15/0.14 s versus 2.28/3.45 s, with different PCM durations. On the
subsequent bounded streaming diagnostic, one-worker-per-utterance and
separate worker/speaker cores improved the Kome-min short/long cases
(RTF 0.957/1.014, zero reported gaps); a multi-segment case had a 39 ms
gap. Standard Kome and Mame still showed sustained RTF > 1 and audible
gaps; all are opt-in experimental developer providers, not a replacement
for the existing default. The diagnostic also observed internal RAM
minimum 1,463 B across the all-preset run. These counters are not a
proof of sufficient memory during concurrent camera/WebRTC workloads,
nor of long-run recovery. The C++ candidate image is 4,067,248 B in the
4,194,304 B factory; the separate measurement image was 4,074,112 B.
Moddable explicit playback previously completed 45 utterances and three
cancellations; the latest C++ source is not a matched JS performance
result.

For device acceptance, measure cold/warm SD load and hash, synthesis
time, first PCM, queue occupancy, output gaps, internal/DMA/PSRAM
free and largest blocks, worker/feeder stack margins, UI cadence,
cancellation and recovery over repeated utterances. A fixed finite
prefill cannot mask sustained producer RTF > 1. Do not change audio
sample rates or task priorities without matched physical evidence.

The upstream ports declare Apache-2.0 and identify derivative Chibi-TTS and
Irodori-TTS voice-model lineage, IPA dictionary, Unicode and English resources.
Preserve their complete `LICENSE`, `NOTICE` and `LICENSES/` records.
No upstream source, model bytes, or licenses are vendored in this PR; local
dependencies supply them. The model-enabled developer build copies notices to
C++ `build/stackchan-local-tts-notices/` or Moddable
`dist/generated/local-tts-notices/`. The C++ public ZIP comment format cannot
carry the full additional notices and its packager rejects this developer
variant. The standard public release remains unchanged until the release
format includes full notices and redistribution terms and device acceptance
are reviewed.
