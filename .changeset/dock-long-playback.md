---
'stack-chan': patch
---

Prevent the USB audio worker from running out of memory and restarting the device during long Dock replies. Reuse one receive buffer for fragmented frames and reserve room for queued audio.
