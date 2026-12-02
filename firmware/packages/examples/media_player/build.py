"""Build the independent HTTP(S) MP3 receiver for a finite track or a radio stream."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--url", help="Build the single-source tap-to-play MOD for this URL")
parser.add_argument("--live", action="store_true")
parser.add_argument("-o", "--output", required=True, type=Path)
args = parser.parse_args()
if not args.url:
    if args.live:
        parser.error("--live requires --url")
    subprocess.run(
        [
            sys.executable,
            here.parents[2] / "ports/esp_idf/tools/mod.py",
            "build",
            here / "mod.cpp",
            here.parent / "podcast/xml/yxml.c",
            "-o",
            args.output,
        ],
        check=True,
    )
    sys.exit(0)
url = urlsplit(args.url)
if (url.scheme not in {"http", "https"} or not url.hostname or url.username or url.password
        or len(args.url.encode()) > 2048 or any(ord(c) < 32 for c in args.url)):
    parser.error("use an HTTP(S) MP3 URL without credentials, up to 2048 bytes")
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "configured.cpp"
    source.write_text(f"#define STACKCHAN_MEDIA_URL {json.dumps(args.url, ensure_ascii=False)}\n"
                      f"#define STACKCHAN_MEDIA_LIVE {int(args.live)}\n"
                      f'#include "{(here / "mod.cpp").as_posix()}"\n', encoding="utf-8")
    subprocess.run(
        [
            sys.executable,
            here.parents[2] / "ports/esp_idf/tools/mod.py",
            "build",
            source,
            "-o",
            args.output,
        ],
        check=True,
    )
