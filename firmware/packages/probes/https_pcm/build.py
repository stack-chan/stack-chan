"""Build the HTTPS PCM MOD for the verifier's HTTPS origin."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--origin", required=True)
    parser.add_argument("--source", type=Path, default=HERE / "mod.cpp", help="MOD source file")
    parser.add_argument("--compiler")
    parser.add_argument("--linker")
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    origin = args.origin.removesuffix("/")
    url = urlsplit(origin)
    if (url.scheme != "https" or not url.hostname or url.path or url.query or url.fragment
            or url.username is not None or url.password is not None or not origin.isascii()
            or any(ord(c) < 33 or c in '\\"' for c in origin) or len(origin) > 360):
        parser.error("--origin must be an HTTPS origin without credentials or a path")
    with tempfile.TemporaryDirectory() as temp:
        unit = Path(temp) / "https_pcm.cpp"
        unit.write_text(f"#define STACKCHAN_PCM_ORIGIN {json.dumps(origin)}\n"
                        f'#include {json.dumps(args.source.resolve().as_posix())}\n', encoding="ascii")
        command = [
            sys.executable,
            HERE.parents[2] / "ports/esp_idf/tools/mod.py",
            "build",
            unit,
            "-o",
            args.output,
        ]
        for name in ("compiler", "linker"):
            if value := getattr(args, name):
                command.extend(["--" + name, value])
        subprocess.run(command, check=True)


if __name__ == "__main__":
    main()

