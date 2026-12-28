"""Check one CoreS3 USB PCM call with a deliberately saturated playback queue."""

from pathlib import Path
import re
import sys


def verify(log: str):
    clips = log.split("usbpcm: playing=1")[1:]
    if len(clips) < 3 or any(not re.search(r"duplex-stat: .*\bsound=[1-9]", clip) for clip in clips):
        raise SystemExit("Expected audio output after each of at least three USB inputs")
    if re.search(r"\bungated_drops=[1-9]", log):
        raise SystemExit("Microphone frames lost outside playback gating")
    stats = re.findall(r"live-session: playback dropped=(\d+) partial=(\d+)", log)
    if len(stats) != 1:
        raise SystemExit("Expected a single playback summary")
    dropped, partial = map(int, stats[0])
    if dropped:
        raise SystemExit(f"Lost {dropped} incoming packets")
    if not partial:
        raise SystemExit("No partial write exercised")
    if "exit peer=0 failed=0 audio=1 stopped=1" not in clips[-1] or "ended state=0" not in clips[-1]:
        raise SystemExit("Call did not stop cleanly after the last input")
    print(f"PASS: {len(clips)} inputs, {partial} partial writes, clean stop")


if __name__ == "__main__":
    verify(Path(sys.argv[1]).read_text(encoding="utf-8", errors="replace"))
