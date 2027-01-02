# C++ Host SD model pack v1

The model-enabled C++ Host reads verified model files from SD rather than
embedding them in its 4 MiB factory partition. The embedded trial was
4,758,080 B; the current external-model candidate is 4,067,248 B.
The existing `voice_dict` partition has only 138 B unused. Do not change
partitions to fit models. See [local TTS behavior and build instructions](../README.md)
for provider selection, playback, limitations and verification.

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

## Reader and ownership contract

The checked-in catalog pins identifiers, sizes and SHA-256; generated C++
header consistency is tested. Only fixed catalog names are accepted.
The existing card/Bus owner reads 4 KiB chunks with a two-second
cancellable lock acquisition, checks exact EOF, then closes and unmounts
before hashing. No arbitrary MOD paths, SD reads during UI events or
card lock through inference. Synchronous vendor calls are not forcibly
interruptible.

The worker allocates exactly the selected three blobs in PSRAM (Kome min
323,808 B, Kome 369,900 B, Mame 561,956 B). The pinned vendor
`models_in_flash=true` flag prevents duplication despite the owned PSRAM
backing. Ownership lasts through engine destruction; each standard
utterance loads once across its segments. Missing/corrupt assets report
unavailable; allocation, invalid input and cancellation are separate
errors. See the parent README for fallback behavior. Tests exercise
verified reads, missing optional assets, corruption, malformed paths,
allocation failures, cancellation and release ordering, and both actual
external and linked-model vendor paths.

The ordinary distribution remains unchanged. The model-enabled C++
developer variant requires complete notices and is not accepted by the
current public release packager.
