"""Compare the production Playground widgets to the original Piu screen with the requested k8x12 font."""

import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from zlib import crc32

ROOT = Path(__file__).resolve().parents[3] / "ports/esp_idf"
# XS c8fc50f1 miniapp.ts at 320x196, with "16px Open Sans" replaced by "k8x12-12".
FRAMES = {
    "initial": 0x336C4DAC,
    "pressed": 0xE7377D90,
    "toast": 0xC2764EA4,
    "sunset": 0x6ACCCECE,
    "help": 0x0EF24E3A,
}


def main(renderer, node):
    with TemporaryDirectory() as directory:
        folder = Path(directory)
        guest = folder / "playground.scmod"
        subprocess.run(
            [
                sys.executable,
                ROOT / "tools/mod.py",
                "build",
                Path(__file__).with_name("mod.cpp"),
                "-o",
                guest,
            ],
            check=True,
        )
        wasm = folder / "playground.wasm"
        wasm.write_bytes(guest.read_bytes()[20:])
        subprocess.run([renderer, "--playground", wasm], check=True)
        subprocess.run([node, Path(__file__).with_name("test.mjs"), guest, folder], check=True)
        for name, expected in FRAMES.items():
            source = folder / ("initial.nodes" if name == "pressed" else name + ".nodes")
            frame = folder / (name + ".rgb565")
            args = ["50", "180"] if name == "pressed" else []
            subprocess.run([renderer, "--settings-frame", source, "en", frame, *args], check=True)
            raw = frame.read_bytes()
            assert len(raw) == 320 * 240 * 2
            actual = crc32(raw[320 * 44 * 2 :])
            assert actual == expected, f"{name}: {actual:08x}, original XS {expected:08x}"


if __name__ == "__main__":
    main(*sys.argv[1:])
