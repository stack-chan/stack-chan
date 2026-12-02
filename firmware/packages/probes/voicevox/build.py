"""Build a VOICEVOX MOD for the supplied LAN engine endpoint."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--engine", required=True, help="LAN VOICEVOX base URL, e.g. http://192.168.1.10:50021")
parser.add_argument("--style", type=int, default=1, help="VOICEVOX speaker style ID")
parser.add_argument("--text", default="こんにちは、スタックチャンです。")
parser.add_argument("-o", "--output", type=Path, required=True)
parser.add_argument("--compiler")
parser.add_argument("--linker")
args = parser.parse_args()
engine = args.engine.rstrip("/")
url = urlsplit(engine)
if url.scheme not in {"http", "https"} or not url.hostname or url.query or url.fragment or url.username:
    parser.error("--engine must be an http(s) base URL")
if not 0 <= args.style <= 0xffffffff or not args.text or "\x00" in args.text:
    parser.error("a nonempty utterance and an unsigned 32-bit style are required")
with tempfile.TemporaryDirectory() as work:
    source = Path(work) / "configured.cpp"
    source.write_text(f"#define STACKCHAN_VOICEVOX_ENGINE {json.dumps(engine)}\n"
                      f"#define STACKCHAN_VOICEVOX_STYLE {args.style}u\n"
                      f"#define STACKCHAN_VOICEVOX_TEXT {json.dumps(args.text, ensure_ascii=False)}\n"
                      f'#include "{(HERE / "mod.cpp").as_posix()}"\n', encoding="utf-8")
    cmd = [
        sys.executable,
        HERE.parents[2] / "ports/esp_idf/tools/mod.py",
        "build",
        source,
        "-o",
        args.output,
    ]
    if args.compiler:
        cmd.extend(["--compiler", args.compiler])
    if args.linker:
        cmd.extend(["--linker", args.linker])
    subprocess.run(cmd, check=True)
