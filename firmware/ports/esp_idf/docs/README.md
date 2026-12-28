# CoreS3 C++ Port Documentation

[日本語](./README_ja.md)

This index covers the experimental ESP-IDF 6.1 C++ host and WebAssembly MOD platform for M5Stack CoreS3 / M5StackChan CoreS3. See [CoreS3 C++ Host README](../README.md) for the port entry point and [CoreS3 C++ MOD SDK](../../../sdk/README.md) for standalone MOD packaging and examples.

## Setup, flashing, and preferences (`setup/`)

- [Environment setup](./setup/getting-started.md) ([日本語](./setup/getting-started_ja.md))
- [Building and flashing host and MODs](./setup/flashing-firmware.md) ([日本語](./setup/flashing-firmware_ja.md))
- [Web firmware installer compatibility and CLI alternative](./setup/flashing-firmware-web.md) ([日本語](./setup/flashing-firmware-web_ja.md))
- [Device settings and Web Preferences over BLE](./setup/setting-preferences-web.md) ([日本語](./setup/setting-preferences-web_ja.md))

## MOD development (`mod/`)

- [MOD implementation guide](./mod/implementation-guide.md) ([日本語](./mod/implementation-guide_ja.md))
- [MOD SDK and ABI reference](./mod/api.md) ([日本語](./mod/api_ja.md))
- [Localization](./mod/localization.md) ([日本語](./mod/localization_ja.md))
- [Local peer communication](./mod/local-peer-communication.md) ([日本語](./mod/local-peer-communication_ja.md))
- [Mini apps (Japanese)](./mod/mini-apps_ja.md)

## Voice, TTS, and AI (`voice/`)

- [Text-to-Speech on CoreS3 (C++)](./voice/text-to-speech.md) ([日本語](./voice/text-to-speech_ja.md))
- [Offline Japanese synthesis with `stackchan-voice`](./voice/stackchan-voice.md)
- [sanoTTS-jp support status (not supported, Japanese)](./voice/sanotts_ja.md)
- [Voice conversation quickstart](./voice/voice-quickstart.md)
- [STT and TTS adapter implementation guide (Japanese)](./voice/stackchan-voice-adapters.md)
- [AI tool execution and MCP](./voice/ai-tools.md)

## Host internals, hardware, and rendering (`host/`)

- [Android USB Audio Dock (Japanese)](./host/android-usb-audio.md)
- [M5StackChan CoreS3 smoke check](./host/m5stackchan-cores3-smoke.md)
- [Hardware testing on CoreS3](./host/hardware-test.md) ([日本語](./host/hardware-test_ja.md))
- [Rendering architecture and performance verification](./host/rendering-performance.md)
- [SD card MOD loading on CoreS3](./host/sd-files.md)
- [Image faces and ImageAvatarPack](./host/image-face.md)

## Related references

- [Partition layout (`partitions.csv`)](../partitions.csv)
- [External servo driver configuration (`external-servos.md`, Japanese)](../components/robot_io/external-servos.md)
- [Moddable (JavaScript) port documentation](../../moddable/docs/README.md)
