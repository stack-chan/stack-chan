---
'stack-chan': patch
---

Reduce idle display touch reads on M5StackChan CoreS3 after GPIO21 signals a confirmed touch. Keep polling during gestures and resume regular reads if the shared line misses a contact.
