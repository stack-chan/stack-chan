# Voice path verification

The installed MOD tests build both direct provider packages from nested `config.voicePathCheck` examples. Each package runs through the exported lifecycle with the host's wasm3 limits. From the configured `tests/installed_mod` build directory, build the `ai_stackchan_replay` target and run `ctest -R voice-path- --output-on-failure`.

## CoreS3 direct providers

COM12 supplied the microphone and loudspeaker. A TLS server on the local network checked the multipart 16 kHz recording, the model request and the 24 kHz speech request. The second model request had to contain the exact first question, first answer and second question, in that order. Each speech response contained 24,000 frames of synthetic mono PCM.

| Model protocol | Microphone frames, turns 1 and 2 | Submitted frames | Mixer output frames at 48 kHz | Mixer peak | Underruns |
| --- | --- | ---: | ---: | ---: | ---: |
| Responses SSE | 14,720 / 15,040 | 48,000 | 96,000 | 45 | 0 |
| Chat Completions SSE | 14,720 / 14,400 | 48,000 | 96,000 | 45 | 0 |

The test measures the digital audio path. The speech and model responses are local fixtures. Live provider recognition quality and perceived audio quality require a separate listening test.

To repeat either measurement, set `--kind` to `responses` or `chat`. Use the development computer's private IPv4 address and its trusted fixture certificate. The first command builds a package that contains only fixture credentials. Run the second on Windows with the touch-console, servo-none fixture host and the device's original artifacts.

```sh
python direct_cores3.py --bind <private-ip> --kind responses --build responses.scmod
python trial.py --port COM12 --host fixture.bin --sdkconfig fixture.sdkconfig \
  --original-host original.bin --original-mod original.scmod --table partition-table.bin \
  --package responses.scmod -- direct_cores3.py --bind <private-ip> --kind responses \
  --certificates <tls-directory>
```

`trial.py` stores the six-region backup under Windows current-user DPAPI. With `--baseline`, it verifies every saved region against the device before starting. It verifies the six regions and the original ready slot after each run and also restores them if the exercise fails.
