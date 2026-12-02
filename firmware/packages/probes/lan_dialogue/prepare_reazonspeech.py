"""Install the Japanese recognizer and its ONNX weights in a per-user directory."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import urllib.request

MODELS = {
    "encoder-epoch-99-avg-1.int8.onnx":"2c7bd08a8a99f9ddd0d9e458456577b1f6279214e51426f114f9eced44c54e1d",
    "decoder-epoch-99-avg-1.onnx":"58b18211ae06265466bfa17172dab574df94f76c8bcb61a3640c28ba860e4124",
    "joiner-epoch-99-avg-1.int8.onnx":"49cc7ea1d3d35a40a27442db5e89996da64bf0e683a903dce76e99e57a12e4de",
    "tokens.txt":"2c3ac659818a48a0c04010e0593bbc4d7c8a24a054340b01131499c05fd52def",
}


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory",type=Path,
                        default=Path(os.environ.get("LOCALAPPDATA",Path.home()))/"stackchan-dialogue")
    args = parser.parse_args()
    target = args.directory/"models/reazonspeech-k2"
    target.mkdir(parents=True,exist_ok=True)
    for name, checksum in MODELS.items():
        dest = target/name
        if dest.is_file() and digest(dest) == checksum:
            continue
        url = f"https://huggingface.co/reazon-research/reazonspeech-k2-v2/resolve/main/{name}?download=true"
        with tempfile.NamedTemporaryFile(dir=target,delete=False) as file:
            temporary = Path(file.name)
        try:
            with urllib.request.urlopen(url,timeout=60) as response, temporary.open("wb") as file:
                shutil.copyfileobj(response,file)
            if digest(temporary) != checksum:
                raise ValueError(f"Incorrect SHA-256 for {name}")
            temporary.replace(dest)
        finally:
            temporary.unlink(missing_ok=True)
    subprocess.run([sys.executable,"-m","pip","install","--disable-pip-version-check","--no-cache-dir",
                    "--only-binary=:all:","--upgrade","--target",str(args.directory/"sherpa"),
                    "sherpa-onnx==2.0.3","numpy==2.5.5"],check=True)


if __name__ == "__main__":
    main()
