# C++ Host 4 MiB: SD model pack v1

Status: catalog, provisioning, typed SD reader, and worker-owned model loader
implemented and exercised in native tests. The model-enabled C++ ESP-IDF Host
linked inside 4 MiB; standard-say physical acceptance is currently blocked
by a device diagnostic failure. Model bytes
are not checked into this repository. The checked-in catalog is the trust root;
an SD file does not get to redefine allowable input IDs, names, sizes or hashes.

## Fit and defaults

The previous CoreS3 C++ full trial linked 4,758,080 B. The real orange factory is
4,194,304 B at 0x10000: overflow 563,776 B. The map has a single shared reading
blob (252,762 B); the 30k alternative and duplicate Mame reading blob were already
GC-discarded. The six remaining model files are 696,658 B total.

| Approach | Estimated size effect | UX / constraints |
| --- | ---: | --- |
| Embed all models | 4,758,080 B actual | Does not fit; no flash |
| Kome min only, discard Mame all + normal Kome | ~502 KB saving | Still ~60 KB overflow; Mame unavailable; removing words further sacrifices reading quality and still needs size proof |
| Existing voice_dict | 138 B free | The 2,097,014 B existing dictionary in 2 MiB has no useful room; do not modify it |
| Externalize all 6 models | 4,063,664 B actual | 130,640 B remaining in 4 MiB; both engines retained |

The embedded and SD figures are actual full image sizes; the single-model row is estimated. Do not change NVS, PHY, factory, MOD slots,
voice_dict, or bootloader to fit. Keep existing camera, WebRTC, wakeword, voice
and song features. Keeping the min acoustic blob in flash alone would not enable
Japanese text without the separate reading blob and would consume ~17.5 KB of
headroom unnecessarily. Use the SD pack for both acoustic and reading models.

When no explicit saved user TTS choice exists, choose Kome min as effective
default if its three pinned model files are available; if not, use the present
standard offline audio renderer (C++ ModAudioChannels::render_, Moddable existing
standard speech player). Do not rewrite an explicit saved choice or switch to
network TTS. The initial implementation logs fallback; future device/agent UI should display a simple status such as “Kome min: SDモデル未検出、
既存音声を使用”. Explicit Kome standard and Mame requests succeed only when their own
three files are validated. `koe`/sing continues on the existing StackchanVoice
path. An explicit comparison request using LocalSpeech/LocalModelTTS must return
unavailable/error if that model pack is missing/corrupt, not silently play a
fallback and mislabel it as Kome/Mame. Default `say` may fall back to the existing
renderer **only before the first PCM sample** on model-unavailable/invalid pack;
never restart or switch voice after partial playback or after cancellation.

Moddable's current working Host can retain the embedded path while both ports
keep the same provider identifiers, text/speed/voice/output format, playback
lease, cancellation, and status behavior. Later it may opt into the same SD
model provider, without changing existing JS or C++ MOD interfaces.

## Provisioning (PC only, not an on-device-write operation)

The local script validates pinned checkouts. The optional explicit
`prepare-sources` command prepares absent roots in a shared cache; firmware
builds and pack staging never fetch. First check both roots. To create a new local
content directory, run `stage` with an explicit new path, not over an existing
pack; it copies all model assets and both upstream LICENSE/NOTICE/LICENSES
records, verifies every blob, and renames from staging only after validation.
Both developer firmware builds also copy the full source notices to their
generated output; the existing C++ public release packaging refuses this
model-enabled variant pending a license-capable release format.

```
python3 model_pack.py verify-sources --kome /path/kome --mame /path/mame
python3 model_pack.py stage --kome /path/kome --mame /path/mame --output /tmp/tts-v1
python3 model_pack.py verify-pack /tmp/tts-v1
```

The owner copies the verified directory contents to `stackchan/tts/v1/` on the
SD card. This is **separate from `/sdcard/mods/*.scmod`**; no MOD installer behavior
or SD MOD names change. A pack can have only the three required Kome-min blobs;
missing optional profile files are reported but don't disable Kome min. The
all-in-one personal pack is only ~697 KB plus license text. One yomi file serves
both engines. The fixed JSON produces a C++ catalog header via
`python3 model_pack.py emit-header > local_tts_model_catalog.hpp`; tests verify
no drift. A future firmware build must include this header from its pinned source,
not parse a potentially modified SD catalog. Individual regular-file byte count
and SHA-256 are mandatory. Do not load arbitrary filenames, zip archives or
network URLs from an SD manifest.

## Firmware integration design

1. Build flag C++ only (`STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS`), wired through
   `ports/esp_idf/CMakeLists.txt` to the common component. The embedded path for
   Moddable remains unchanged initially. In the external C++ branch there must
   be **no reachable model getter calls**, including upstream default-config
   macros. Upstream pinned `kome_tts_create`/`mame_tts_create` accept supplied
   blobs; their code does not call model accessors implicitly. Model CMake files
   may compile the model objects but linker GC must discard all six payloads.
   If not, use an owned component source list excluding model C arrays; avoid
   editing shared SDK/cache. Map and final size gates verify that no model data
   blobs survive, not just the library name.
2. Extend existing `sc_local_tts_stream` with an optional model-loader interface
   (worker-only callback plus owned model context + `release`) or a new owned
   preset start entrypoint. Preserve the existing borrowed-config entrypoint
   for PC test/Moddable. Register the static model source from the ESP-IDF Host
   platform before calls, keeping the shared core independent of board-specific SD.
   Allocate the exact three selected blobs once in PSRAM;
   expected total per invocation: Kome min 323,808 B, Kome 369,900 B, Mame
   561,956 B (plus 16,384 B PCM ring and measured vendor working allocations).
   Do not load all variants in memory together. The engine's pinned
   `models_in_flash=true` flag really means “do not duplicate blobs to PSRAM”
   (checked source copies only if this flag is false and !internal_ram_only).
   It is safe to set for already-owned PSRAM blobs if pointer lifetime and
   alignment are satisfied; test with actual vendor implementation. Owner
   memory lasts until `sc_local_tts_destroy(engine)` after worker stops. Release
   blobs once in worker terminal path; detach only marks cancellation and cannot
   free live vendor inputs. Failed allocation, invalid hash, partial reads,
   cancellation during loading or before `create` all unwind exactly once.
3. Use board's existing `stackchan_sd_card.cpp` card/Bus ownership: mountPoint
   `/sdcard`, cardMutex, SPI bus guard which toggles GPIO35 input before transfer.
   Add typed `readModel(ModelId, ...)` or a content reader internal to the same
   SD component with fixed `/sdcard/stackchan/tts/v1` mapping; never open arbitrary
   paths from MOD and never mount independent SPI bus. Read 4 KiB chunks under
   the existing Bus ownership, recheck exact EOF, close and unmount before hashing all three bounded
   blobs and starting synthesis. Reuse the same card lock so model and MOD reads
   don't race. Do not hold the shared bus through inference. Cancellation checked
   before mount, between chunks, before engine creation and during enqueue.
   Board SPI/card locks currently use blocking mutexes and vendor SD mount/read
   are synchronous. Model reads use cancellable two-second try-locks for card/bus acquisition;
   existing ordinary MOD APIs and cleanup retain blocking lock semantics; account for noninterruptible synchronous calls and do
   not claim a complete liveness proof. Do not delete an active worker to break
   a wait. No SD reads on UI/XS/WASM scheduler tick.
4. Missing/corrupt/too-large/unavailable pack must map to a distinct status from
   malformed input, cancellation and busy. Append an enum value (do not shift
   `SC_LOCAL_TTS_BUSY == 6`, used by current XS wrapper). Existing C++ host-call
   maps distinct `SC_UNAVAILABLE` to explicit LocalSpeech failure and JS to
   `unsupported`/provider-unavailable; default renderer logs effective fallback (device UI remains a follow-up). Update
   `local_speech_render.hpp` and audio-render selection to fallback only on
   pre-output pack-unavailable for default `say` under the same speaker lease.
   Existing `ModAudioChannels::say` acquires one transient lease and invokes
   selected render function; jobs capture the same selected function. The
   fallback must not reacquire output or play through the engine's own I2S.
   `LocalSpeechTTS` explicit callers never pretend to have the requested model.
5. Initial implementation loads cold every invocation; don't add cache until
   measuring latency and PSRAM recovery. If loader caches PSRAM blobs later,
   immutable verified contents belong to a bounded per-preset cache with clear
   ownership/eviction and card-change policy; cannot be released before worker
   exit. Card removal after a successful fully buffered load need not interrupt
   current inference. Next invocation revalidates missing/corrupt card.

## Test/acceptance

The PC catalog tests exercise exact payload sizing, shared-yomi corruption,
optional profile absence, nonregular files, untrusted extra manifest, catalog
size and generated C++ header. They are not firmware or timing tests.

Native mock tests now cover actual pinned file reads, same-size corruption,
missing optional model, OOM, cancellation, typed traversal refusal, owner release
after engine destruction, detach while worker owns data, exclusive lease, failed
spawn, explicit unavailable, and fallback only before output. Verify both embedded
and external C++ compile against same public API; compare generated 4 MiB app
binary and map, with no model blobs retained. SD card model copies authorized
separately from normal MOD install. Run 100 alternating utterances (existing
15-phrase synthetic corpus) including timestamps/numbers/negative, cancel, restart,
card absence/removal, default/fallback and song regression, standard renderer
return and speaker lease ownership. Measure cold file open/read/hash time,
first audible PCM, total, max PSRAM/internal heap, face rendering, recovery; report
C++ and JS separately and don't extrapolate PC timing to device. Use actual
binary size, exact live table and owner-approved hardware coordination before
any device write.
