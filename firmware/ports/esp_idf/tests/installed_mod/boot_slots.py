"""Exercise actual WASM startup, device leases, A/B selection and recovery."""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))


def main():
    from mod import unpack

    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        guests = []
        for name, mode in (
            ("good", None),
            ("context", ""),
            ("launch", "STACKCHAN_FAIL_LAUNCH"),
            ("closed", "STACKCHAN_CLOSE_AT_START"),
            ("bad-close", "STACKCHAN_BAD_CLOSE"),
            ("bad-abi", "STACKCHAN_BAD_ABI"),
        ):
            source = ROOT.parents[1] / "packages/examples/hand_props/mod.cpp"
            if mode is not None:
                fixture = ROOT / "tests/installed_mod/boot_failure.cpp"
                source = work / (name + ".cpp")
                source.write_text((f"#define {mode} 1\n" if mode else "") + fixture.read_text())
            package = work / (name + ".scmod")
            subprocess.run(
                [sys.executable, ROOT / "tools/mod.py", "build", source, "-o", package], check=True
            )
            guest = package.with_suffix(".wasm")
            guest.write_bytes(unpack(package.read_bytes())[0])
            guests.append(guest)
        result = subprocess.run(
            [sys.argv[1], "--boot-slots", *guests],
            stdout=subprocess.PIPE,
            text=True,
            check=True,
            timeout=30,
        )
        records = result.stdout.splitlines()
        assert "mod-boot: ready slot=mod_a generation=2" in records
        assert any(line.startswith("mod-boot: reject slot=mod_b generation=5:") for line in records)
        assert any(line.startswith("mod-boot: recovery") for line in records)


if __name__ == "__main__":
    main()
