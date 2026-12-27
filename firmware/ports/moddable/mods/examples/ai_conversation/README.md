# AI conversation

This Host API 9 MOD starts in **Off**. Open the Drawer and choose **AI conversation** to change modes. Switching modes stops the current session and releases its audio before enabling the next mode.

| Mode | How to use it |
| --- | --- |
| **Cascaded** | Hold button A or the on-screen talk button while speaking. Release to transcribe with Whisper, generate a reply with OpenAI Responses, and play it through TTS. |
| **Live WebRTC** | Select **OpenAI 会話** in the Drawer to connect or disconnect. Speak normally after connecting. The Drawer also provides microphone mute and, on compatible hosts, hands-free wake-word activation. |
| **Off** | End the conversation and release the microphone and speaker. |

## Configuration

Use a Host API 9 firmware build with a working microphone, speaker, and network connection. Configure the host's `ai.token` preference with an OpenAI API key. Cascaded mode also uses `ai.model` and `ai.voice` when set. If `tts.type` is `sanotts`, Cascaded mode uses the host's local voice. The MOD shows the voice credit when it uses the sanoTTS engine. See the [sanoTTS setup guide](../../../docs/voice/sanotts_ja.md).

Live WebRTC requires a host compiled with the native WebRTC provider. It uses the Live model, Responses delegation model, voice, instructions, and gain in [manifest.json](./manifest.json). To override the Live key or enable Decisions reactions, copy [manifest.local.example.json](./manifest.local.example.json) to `manifest.local.json` and build that manifest. Keep keys private. A key embedded in a MOD archive is readable by anyone who receives the archive.

### Wake word

On a host with WakeNet, select **ウェイクワード待機** to listen locally for “Hi, Stack Chan.” The detector releases the microphone before starting WebRTC. An ordinary remote disconnect can rearm the detector, while manual stop, switching modes, or closing the MOD turns listening off. The [conversation architecture guide](../../../../../../docs/architecture/voice-conversation-boundaries.md) describes the audio ownership rules.

## Build and test

Run these commands from `firmware/`.

```sh
npm run mod:build -- mods/examples/ai_conversation/manifest.json
npm run test:ai-conversation
npm run test:moddable -- mods/examples/ai_conversation host/modules/ai/__tests__/dialogue-smoke host/modules/ai/__tests__/dialogue-chatgpt host/modules/ai/__tests__/chatgpt-fetch
```
