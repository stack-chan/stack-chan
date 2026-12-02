---
'stack-chan': minor
---

CoreS3 speaker-only playback can opt into native buffering to keep audio playing while the main JavaScript VM is busy. Set `nativeBuffering: true` when acquiring an unmetered playback lease. The resulting PCM sink also exposes an optional `bufferedWriter` for synchronous partial writes and notifications when more space is available.
