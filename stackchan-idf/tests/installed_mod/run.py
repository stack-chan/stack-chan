"""Run the installed bridge against hand_props, voice_echo, and optionally drawer and miniapp packages."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
from mod import unpack

with tempfile.TemporaryDirectory() as tmp:
    files = []
    for package in sys.argv[2:]:
        wasm, _ = unpack(Path(package).read_bytes())
        path = Path(tmp) / (Path(package).stem + ".wasm")
        path.write_bytes(wasm)
        files.append(path)
    subprocess.run([sys.argv[1], *files], check=True, timeout=30)
