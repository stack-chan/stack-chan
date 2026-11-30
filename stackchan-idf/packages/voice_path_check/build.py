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
    origin = settings.get("origin", "").rstrip("/")
    url = urlsplit(origin)
    if route == "lan" and (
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
    extra = ""
    if route == "lan":
        source = "mod.cpp"
        defines = {"STACKCHAN_PCM_ORIGIN": origin}
    elif route == "xiaozhi":
        source = route + "/mod.cpp"
        config = settings.get("xiaozhi", {})
        if not isinstance(config, dict):
            parser.error("expected a route settings object")
        compact = json.dumps(config, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
        extra = (
            "namespace voice_path { inline constexpr char routeConfig[] = "
            + json.dumps(compact)
            + "; }\n"
        )
        defines = {}
    else:
        parser.error("expected route lan or xiaozhi")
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
            + "".join(f"#define {name} {json.dumps(value)}\n" for name, value in defines.items())
            + extra
            + f"#include {json.dumps((HERE / source).as_posix())}\n",
            encoding="utf8",
        )
        subprocess.run(
            [sys.executable, HERE.parents[1] / "tools/mod.py", "build", unit, "-o", args.output],
            check=True,
        )


if __name__ == "__main__":
    main()
