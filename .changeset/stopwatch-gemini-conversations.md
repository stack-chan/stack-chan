---
'stack-chan': minor
---

MODs can now pass the speech provider from `context.conversation.GeminiSpeechTTS.create({ apiKey })` to `CascadedConversation`. M5StopWatch buffers Gemini replies across synthesis requests and converts audio to the speaker's sample rate automatically.
