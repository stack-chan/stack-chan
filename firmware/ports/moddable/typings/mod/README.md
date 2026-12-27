# Building a MOD outside this repository

Start with [the Japanese guide](../../tools/mod-cli/GUIDE.ja.md) and [hello](../../tools/mod-cli/examples/00-hello).
Build from your own npm project with `stackchan-mod build`. The compiler accepts
TypeScript, includes the public declarations and stamps the host generation.
It never builds or installs the host.

For maintainers, generate the Linux x64 compiler package in `firmware`:

```sh
npm run mod:pack-tools -- ./packages --bundle-linux-x64
```

Omit `--bundle-linux-x64` to pack the CLI and declarations without the
compiler tools. That variant needs the matching Moddable tools on the PATH.

Use the context factories to configure HTTP and Conversation, then call
`start()` on the returned value. Creating one does not bind the port or acquire audio.
Both return a Result with an owned handle on success; close the handle to end
only that server or session. Closing the context also releases active handles.
Because these APIs perform I/O at start, HTTP binds the port immediately and
voice waits for the microphone, speaker, and provider.
the CLI rejects direct runtime imports of the host HTTP and voice modules.
Plain HTTP listeners are visible on the device's network. Do not expose
private data or device controls with this sample.

These MODs require host API 9. The firmware is a separate artifact.
ESP-IDF uses a different MOD format and does not load XSA.

## GuruguruFace on M5StopWatch

The nine head poses follow gaze with hysteresis. The artwork uses a shared
blink sprite when either eye is below half open. Mouth openness of 0.5 or
more shows the open sprite. For visible speech on this face, alternate between
0 and 1. Continuous mouth shapes and independent winks require another face.

## Gemini speech in a cascaded conversation

Use the host's speech provider with your existing STT, agent, and turn detector.
The host selects the speaker format and buffering. Supply the API key at runtime.

```ts
const { GeminiSpeechTTS, CascadedConversation } = context.conversation
const speech = GeminiSpeechTTS?.create({ apiKey })
if (!speech?.ok) return
const prepared = CascadedConversation.create({
  provider: { stt, agent, turnDetector, tts: speech.value, voice: 'Leda' },
})
if (prepared.ok) await prepared.value.start()
```

The factory is optional because earlier API 9 hosts lack it. A speech provider
belongs to the MOD context that created it. Closing that context cancels active
synthesis and prevents new calls to `open()`. Hosts without Gemini speech return an
`unsupported` result. Leave `mediaBudget` unset to use the host's playback budget.
