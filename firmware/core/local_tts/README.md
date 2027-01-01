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
model speech and explicit PCM streaming now use the same bounded worker. C++
streaming is a developer candidate, not a demonstrated continuous playback
replacement yet. The standard speaker renderer falls back to the existing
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
Standard speech conservatively splits at up to 128 bytes on a sentence/phrase
boundary when possible, without truncation. This bounds input latency while
segment lengths and SD load time are measured; it is not a PCM-buffer limit.
Each segment releases its model worker but retains the speaker lease and
physical preparation. This avoids repeated physical drain/reopen, though
SD verification and initialization per segment can still cause a gap.
Measure model-load counts and audible inter-segment gaps before introducing
a persistent model cache. The standard speaker fails immediately on a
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

The stream has a 30-second active work budget (including setup and teardown),
a 60-second output limit (1,440,000 PCM samples), a two-second ring-full
no-progress deadline, a 35-second consumer producer-progress deadline, and
a derived 95-second wall limit per stream. Only actual consumer advancement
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

Measured on the model-enabled developer builds: Moddable explicit speaker
playback 45/45 utterances, cancellation 3/3, and ordinary say/sing accepted
by the owner; median first visible output level Kome min 318 ms, Kome 444 ms,
Mame 579 ms. The C++ SD-model Host linked 4,063,664 B versus 4,194,304 B
factory (130,640 B remaining). Host link and mock checks do not establish C++
real-device voice quality or a 100-utterance memory-recovery result. A C++ order-isolation diagnostic played PCM with the speaker reserved before
model initialization (28,160 submitted samples, 56,320 output frames), but
the same 512-frame write failed when model initialization preceded speaker
reservation. This motivates the preparation contract above. The corrected standard renderer completed two utterances (27,648 input
samples and 55,296 output frames each) and a cancellation on CoreS3.
All three explicit presets completed. Kome and Mame triggered the idle-task
watchdog on that diagnostic build, and the measured output gaps ranged from
about 199 ms (Kome min) to 821 ms (Mame). The standard short phrases had
maximum gaps of 58–72 ms; these counters do not establish audible quality.
Cooperative scheduling completed all three explicit presets on CoreS3
without a watchdog marker in the observed run. The standard short phrases
generated 27,648 samples (1.152 seconds) in 3.151–3.656 seconds of synthesis.
For a constant-rate producer delivering S samples at real-time factor RTF,
continuous playback requires an initial buffer of at least
`S * max(0, 1 - 1/RTF)` samples. The measured old synthesis RTF of 2.74–3.17
for 27,648 samples therefore needed roughly 17,500–19,000 samples before
playback, beyond the 8,192-sample ring. Actual callback variability can require
more. This is a measured-rate bound, not a regression test of the driver. In a subsequent physical C++ diagnostic with buffered standard playback,
both normal utterances produced the same 27,648 input samples and 55,296
output frames, with zero reported output underruns and zero maximum output
gap. Synthesis took 2.120–2.614 seconds; worker lifetime including model setup
and teardown was 2.699–3.223 seconds. Cancellation produced no PCM and the
following utterance completed. These are numeric results, not an independent
audible quality assessment or a matched comparison to the Moddable build.
The follow-up delayed-reservation diagnostic on the same C++ target also
completed both normal utterances with zero reported underruns and cancelled
one before output. Synthesis took 0.937–1.015 seconds; total worker time was
2.269–2.867 seconds, including 1.205–1.881 seconds to load and verify the SD
model pack. These are short Kome-min phrases, not a general latency guarantee.
The same short text on the Moddable host produced 27,648 PCM samples in
655 ms using a direct consumer without speaker backpressure; its standard
say completed in 1,518 ms. The two builds use different model storage,
RTOS/heap and playback paths, so this is not an intrinsic model benchmark.
No-speaker C++ synthesis of the same phrase took 989 ms, with 2,369 ms total
worker lifetime.

A previous buffered-candidate comparison of FormantTTS and Kome-min on the same CoreS3 Host,
voice volume and kana phrases ran 16 cases, including silent PCM consumption
and actual playback, two repetitions each. The following medians are not
model-intrinsic benchmarks; durations differ between renderers. Direct PCM
RTF includes setup except the explicitly identified Kome vendor synthesis RTF.

| Short / long kana | FormantTTS | Kome-min |
|---|---|---|
| PCM duration | 0.56 / 1.88 s | 1.15 / 2.97 s |
| Direct PCM elapsed | 0.13 / 0.36 s | 2.63 / 3.57 s |
| Synthesis RTF | 0.24 / 0.19, including lightweight setup | 0.82 / 0.74, vendor only |
| First PCM in standard playback | 0.15 / 0.14 s | 2.28 / 3.45 s |
| Standard playback job elapsed | 0.80 / 2.25 s | 3.51 / 6.49 s |
| Direct internal memory peak delta | 0.7 / 0.9 KiB | 43.5 / 43.1 KiB |
| Direct PSRAM peak delta | 30.7 / 51.0 KiB | 963 / 966 KiB |

Kome-min SD loading and verification took 1.915 seconds on the first case and
1.152–1.341 seconds later; engine creation took 34–39 ms. Kome-min completed
all four actual playback cases without reported output gaps, while FormantTTS
had one gap in each long case of 146–149 ms. Renderer-loop maximum intervals
were comparable in this short benchmark, but it did not measure active CPU
utilization or equivalent phonetic quality. These substantial latency and
memory differences are why the existing default is retained. Moddable's
StackchanVoice and local model were not compared under these same conditions.
Optimize and measure the streaming candidate before changing the current
provider defaults or calling it ready for uninterrupted speech. On the same
orange diagnostic, direct Kome-min long synthesis took 2.516 s for 3.25 s
of PCM (RTF 0.77); preprepared speaker without writes took 2.806 s (0.86),
while speaker-active streaming took 4.921 s (1.51). A sustained RTF greater
than 1 cannot be compensated by any fixed finite prebuffer for unbounded
utterances. The observed slowdown during physical playback, rather than
SD setup alone, needs isolation.

For the next matched device comparison, measure model initialization/read
and verification, direct sink, prepared-only sink, and actual playback with
identical text/volume/rate, including cold/warm and repeated segments.
Record worker core/priority and time, active producer RTF excluding
backpressure, maximum callback gap, queue occupancy, I2S output gaps,
internal/DMA/PSRAM peak and UI cadence. Prefer a sustained RTF at or below
0.85 and zero output gaps/watchdog, including cancellation and replay.
Compare speaker feed/mix time and worker scheduling before changing
priorities; the current 24 kHz to 48 kHz interpolation can use an exact
factor-two midpoint implementation without changing the hardware rate.
Only 16/48 kHz amplifier configurations are currently evidenced in this
driver; do not assume that native 24 kHz is supported. Numeric terminal
metrics do not log speech text or PCM. The prior buffered diagnostics
are not acceptance of this streaming candidate.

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
