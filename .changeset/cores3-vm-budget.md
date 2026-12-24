---
'stack-chan': patch
---

Reserve more memory at startup on M5StackChan CoreS3 to reduce garbage collection during live conversations. This leaves less free PSRAM for other allocations.
