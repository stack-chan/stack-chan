"""Run installed MOD contracts with unpacked guest packages."""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
from mod import unpack

with tempfile.TemporaryDirectory() as tmp:
    arguments = list(sys.argv[2:])
    files = [arguments.pop(0)] if arguments and arguments[0].startswith("--") else []
    for package in arguments:
        wasm, _ = unpack(Path(package).read_bytes())
        path = Path(tmp) / (Path(package).stem + ".wasm")
        path.write_bytes(wasm)
        files.append(path)
    subprocess.run([sys.argv[1], *files], check=True, timeout=30)
