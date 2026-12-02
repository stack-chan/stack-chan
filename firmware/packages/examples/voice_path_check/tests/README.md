# Voice path verification

The installed MOD tests build six ordinary packages from nested `config.voicePathCheck` examples. Each package runs through the exported lifecycle with the host's wasm3 limits. From the configured `tests/installed_mod` build directory, build the `ai_stackchan_replay` target and run `ctest -R voice-path- --output-on-failure`.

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

## CoreS3 WebRTC delegation

On COM12, each ordinary package connected to the same private TLS signaling server and Opus peer. The PC speaker played a four-second 421 Hz tone into the robot's microphone. The peer detected it in the received RTP stream and sent 733 Hz audio back. All three sessions returned HTTP 201, opened the data channel and closed on the drawer's **Stop test** action.

| Delegation | Received RTP packets | Packets containing microphone tone | Device output frames | Playback peak | Separate device model calls | Correlated replies |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| None | 203 | 30 | 326,400 | 1,000 | 0 | 0 |
| Hosted | 194 | 24 | 324,480 | 1,000 | 0 | 0 |
| Client | 153 | 17 | 336,000 | 999 | 1 | 1 |

The peer checked the hosted model selection in the signaling request. For client delegation, it sent transcript events and a duplicate job, accepted the independent HTTPS Responses request only for the expected conversation prefix, and checked the returned commentary's job ID and text. All services in this test ran on the local network. The device counters measure submitted playback. This trial did not measure audible gaps or rendering FPS.

Repeat the commands below for each of `none`, `hosted` and `client`. The fixture host must trust the local certificate, use its private signaling URL, enable the touch console and select the `none` servo driver.

```sh
python live_cores3.py --bind <pc-ip> --delegation client --build client.scmod
python trial.py --port COM12 --host fixture.bin --sdkconfig fixture.sdkconfig \
  --original-host original.bin --original-mod original.scmod --table partition-table.bin \
  --package client.scmod -- live_cores3.py --bind <pc-ip> --device <robot-ip> \
  --delegation client --certificates <tls-directory>
```
