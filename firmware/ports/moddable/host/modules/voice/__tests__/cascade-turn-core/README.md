# Exercise the shared turn core from a normal host

From the firmware directory on Linux, run the normal debug simulator host with a separately built MOD. Use the repository version of the Moddable SDK and its built mcsim, with xvfb-run and dbus-run-session available.

```sh
dir=host/modules/voice/__tests__/cascade-turn-core
npm run build:lin -- -d
npm run mod:build -- "$dir/manifest.mod.json"
node "$dir/run-host.mjs" dist/bin/lin/mc/debug/stack-chan-host/mc.so \
  dist/bin/esp32/debug/cascade-turn-core/cascade-turn-core.xsa
```

The MOD runs in the normal host's launch hook and uses its public voice modules. Fixture microphone, agent, TTS and playback endpoints exercise a spoken turn, interruption during a delayed playback receipt, the following text turn, and a completed response with no audio. The test closes its pipeline before the host starts network services. The generic Linux simulator uses the CoreS3 host's 768-slot XS stack because 384 slots overflow when a MOD creates the pipeline from the normal launch hook.

`STACKCHAN_MODULE_TEST_FILTER=cascade-turn-core npm run test:moddable` runs the same scenario in an isolated XS image. `npm run test:unit` also checks that PCM and the existing microphone and speaker calls share hardware ownership, including closure while acquisition is in flight.
