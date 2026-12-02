import importlib
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(root / "tools"))

timeline = "--timeline" in sys.argv[2:]
fixture = "timeline_mod.cpp" if timeline else "widget_session_mod.cpp"
mode = "--timeline-session" if timeline else "--widget-sessions"
if "--drawer-choices" in sys.argv[2:]:
    fixture = "drawer_choices_mod.cpp"
    mode = "--drawer-choices"

with tempfile.TemporaryDirectory() as tmp:
    package = Path(tmp) / "widgets.scmod"
    subprocess.run(
        [
            sys.executable,
            root / "tools/mod.py",
            "build",
            Path(__file__).with_name(fixture),
            "-o",
            package,
        ],
        check=True,
    )
    guest = package.with_suffix(".wasm")
    guest.write_bytes(importlib.import_module("mod").unpack(package.read_bytes())[0])
    subprocess.run([sys.argv[1], mode, guest], check=True, timeout=15)
