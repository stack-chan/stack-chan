import importlib
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(root / "tools"))

with tempfile.TemporaryDirectory() as tmp:
    package = Path(tmp) / "widgets.scmod"
    subprocess.run(
        [
            sys.executable,
            root / "tools/mod.py",
            "build",
            Path(__file__).with_name("widget_session_mod.cpp"),
            "-o",
            package,
        ],
        check=True,
    )
    guest = package.with_suffix(".wasm")
    guest.write_bytes(importlib.import_module("mod").unpack(package.read_bytes())[0])
    subprocess.run([sys.argv[1], "--widget-sessions", guest], check=True, timeout=15)
