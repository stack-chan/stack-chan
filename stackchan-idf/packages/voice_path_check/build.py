"""Build a voice path MOD from a voicePathCheck settings object."""

import argparse
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    settings = json.loads(args.config.read_text(encoding="utf8"))
    settings = settings.get("config", settings).get("voicePathCheck", settings)
    route = settings.get("route")
    if route != "lan":
        parser.error("expected route lan")
    origin = settings.get("origin", "").rstrip("/")
    url = urlsplit(origin)
    if (
        url.scheme != "https"
        or not url.hostname
        or url.path
        or url.query
        or url.fragment
        or url.username is not None
        or url.password is not None
        or len(origin) > 360
        or any(ord(c) < 33 or ord(c) > 126 or c in '\\"' for c in origin)
    ):
        parser.error("expected an HTTPS origin")
    limit = settings.get("maxMs", 90000)
    if type(limit) not in (int, float) or not math.isfinite(limit):
        limit = 90000
    volume = settings.get("volume", 0.25)
    if type(volume) not in (int, float) or not 0 <= volume <= 1:
        parser.error("volume must be a number between zero and one")
    with tempfile.TemporaryDirectory() as temp:
        unit = Path(temp) / "voice_path.cpp"
        unit.write_text(
            f"#define STACKCHAN_PATH_MAX_MS {int(max(1000, min(limit, 300000)))}\n"
            f"#define STACKCHAN_PATH_VOLUME {volume!r}\n"
            f"#define STACKCHAN_PCM_ORIGIN {json.dumps(origin)}\n"
            f"#include {json.dumps((HERE / 'mod.cpp').as_posix())}\n",
            encoding="utf8",
        )
        subprocess.run(
            [sys.executable, HERE.parents[1] / "tools/mod.py", "build", unit, "-o", args.output],
            check=True,
        )


if __name__ == "__main__":
    main()
