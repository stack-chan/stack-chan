# Firmware documentation

[日本語](./README_ja.md)

This directory contains setup guides, Host API 9 MOD references, voice and TTS documentation, and host-internal technical notes.

## Setup and flashing (`setup/`)

- [Set up the development environment](./setup/getting-started.md) ([日本語](./setup/getting-started_ja.md))
- [Build and flash programs](./setup/flashing-firmware.md) ([日本語](./setup/flashing-firmware_ja.md))
- [Flash firmware from a browser](./setup/flashing-firmware-web.md) ([日本語](./setup/flashing-firmware-web_ja.md))
- [Change preferences from a browser](./setup/setting-preferences-web.md) ([日本語](./setup/setting-preferences-web_ja.md))

## MOD development (`mod/`)

- [MOD implementation guide (Host API 9)](./mod/implementation-guide.md) ([日本語](./mod/implementation-guide_ja.md))
- [Firmware API overview](./mod/api.md) ([日本語](./mod/api_ja.md))
- [Localization](./mod/localization.md) ([日本語](./mod/localization_ja.md))
- [Local peer communication](./mod/local-peer-communication.md) ([日本語](./mod/local-peer-communication_ja.md))
- [Mini apps (experimental, Japanese)](./mod/mini-apps_ja.md)

## Voice and TTS (`voice/`)

- [Text-to-speech](./voice/text-to-speech.md) ([日本語](./voice/text-to-speech_ja.md))
- [Stack-chan Voice](./voice/stackchan-voice.md)
- [sanoTTS offline Japanese TTS (Japanese)](./voice/sanotts_ja.md)
- [Voice pipeline quickstart (host and internal modules)](./voice/voice-quickstart.md)
- [Voice adapters contract (host and adapter authors, Japanese)](./voice/stackchan-voice-adapters.md)
- [AI tool contracts (host and internal modules)](./voice/ai-tools.md)

## Host internals and hardware (`host/`)

- [Android USB Audio Dock protocol (Japanese)](./host/android-usb-audio.md)
- [M5StackChan CoreS3 smoke checks](./host/m5stackchan-cores3-smoke.md)
- [Interactive hardware testing](./host/hardware-test.md)
- [Piu UI performance policy](./host/piu-performance-policy.md)
- [CoreS3 SD files and shared GPIO35 guard](./host/sd-files.md)
- [Image face and image avatar UI](./host/image-face.md)
