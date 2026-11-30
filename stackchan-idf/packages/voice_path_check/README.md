# Voice path check

This installable MOD exercises push-to-talk on the CoreS3 microphone and speaker. Choose **Start test** in the drawer. Once the balloon says **ready: record/send**, choose **Record / Send** to record and choose it again to send. The next recording can start after **turn completed**. The previous question and answer are included in the next model request. **Stop test** or unloading the MOD aborts the current session. Each session expires after 90 seconds and each recording holds up to eight seconds of mono PCM.

The implemented route uses `CascadedConversation` and `ConversationPipeline` with the HTTPS providers from [lan_dialogue](../lan_dialogue/README.md). The LAN service receives 16 kHz PCM for transcription, handles the model request, and streams the Windows TTS reply. Use the service origin and trust configuration described there. The original example's direct Whisper, OpenAI Responses or Chat Completions, OpenAI Speech, WebRTC delegation, WebSocket workers and XiaoZhi v1 routes are pending. USB audio belongs to the separate [usb_audio](../usb_audio/README.md) MOD.

To configure the session deadline and the playback volume, save the settings below to `voice-path.json` and run `python packages/voice_path_check/build.py voice-path.json -o build/voice-path-check.scmod`. The deadline starts when **Start test** is pressed, including time spent waiting for Wi-Fi. It accepts 1,000–300,000 ms. Volume accepts 0–1. The media pipeline uses a 2,000 ms and 128 KiB upper bound.

```json
{"route":"lan","origin":"https://your-service.example","maxMs":90000,"volume":0.25}
```

From `stackchan-idf`, build the package with your service origin:

```sh
python3 packages/https_pcm/build.py --source packages/voice_path_check/mod.cpp \
  --origin https://your-service.example -o build/voice-path-check.scmod
```

The guest fixture uses the packaged WebAssembly and an in-process host. It checks microphone bytes, two model turns with history, synthesized PCM, abort during each request, unavailable network, provider failure, timeout and restart. It uses no network or hardware.

```sh
node packages/voice_path_check/test.mjs build/voice-path-check.scmod
```
