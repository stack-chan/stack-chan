"""Run both fixture modes against files in a private temporary directory."""

import argparse
import subprocess
import tempfile
from pathlib import Path
from shutil import copyfile

from install import payload

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("package", type=Path)
args = p.parse_args()
here = Path(__file__).resolve().parent
archive = args.package.resolve()
with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    stage = root / "firmware/ports/esp_idf/tests/sd_card/portcheck"
    stage.mkdir(parents=True)
    for name in ("console.hpp", "fixture.inc"):
        copyfile(here / name, stage / name)
    copyfile(here / "contract.cpp.in", stage / "contract.cpp")
    for mode in ("seed", "cleanup"):
        payload(stage, archive, mode)
        subprocess.run(["c++", "-std=c++17", stage / "contract.cpp", "-o", root / mode], check=True)
    path = root / "mods/PortCheck20261201.scmod"

    def run(mode, action, expected):
        cmd = f"sdtrial {action} PortCheck20261201.scmod\nsdtrial status\n"
        result = subprocess.run(
            [root / mode], input=cmd, text=True, capture_output=True, cwd=root, check=True
        )
        assert result.stdout.rstrip().endswith("status=" + expected), result.stdout

    run("seed", "seed", "missing-directory")
    path.parent.mkdir()
    for line in (
        "sdtrial seed PortCheck20261201.scmod trailing",
        "sdtrial seed PortCheck20261201.scmod" + " " * 100,
        "sdtrial seed PortCheck20261201.scmod\x00",
        "sdtrial seed other.scmod",
    ):
        result = subprocess.run(
            [root / "seed"],
            input=line + "\nsdtrial status\n",
            text=True,
            capture_output=True,
            cwd=root,
            check=True,
        )
        assert result.stdout.rstrip().endswith("status=ready") and not path.exists()
    run("seed", "cleanup", "ready")
    assert not path.exists()
    path.write_bytes(b"preexisting")
    run("seed", "seed", "collision")
    assert path.read_bytes() == b"preexisting"
    run("cleanup", "cleanup", "mismatch")
    assert path.read_bytes() == b"preexisting"
    path.unlink()
    run("seed", "seed", "created")
    assert path.read_bytes() == archive.read_bytes()
    run("seed", "seed", "collision")
    path.write_bytes(archive.read_bytes() + b"x")
    run("cleanup", "cleanup", "mismatch")
    assert path.exists()
    path.write_bytes(archive.read_bytes()[:-1])
    run("cleanup", "cleanup", "mismatch")
    assert path.exists()
    path.write_bytes(archive.read_bytes())
    run("cleanup", "cleanup", "removed")
    assert not path.exists()
    run("cleanup", "cleanup", "open-error")
    print("Verified exclusive creation, both modes, collision, exact length and cleanup")
