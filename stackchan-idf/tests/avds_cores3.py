"""Verify LCD transfer CRCs for the three original MOD-supplied AVDS presets."""
import argparse
from pathlib import Path
import os
import re
import subprocess
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[1]


def expected():
    source = ROOT / "components/expression"
    avds = ROOT.parent / "core/expression/avds"
    with tempfile.TemporaryDirectory() as tmp:
        objects = []
        for name in ["avds-engine", "avds-render"]:
            obj = Path(tmp) / (name + ".o")
            subprocess.run(
                ["gcc", "-O2", "-ffp-contract=off", "-c", avds / (name + ".c"), "-o", obj],
                check=True,
            )
            objects.append(obj)
        exe = Path(tmp) / ("avds.exe" if os.name == "nt" else "avds")
        subprocess.run(
            [
                "g++",
                "-std=c++17",
                "-O2",
                "-I",
                source / "include",
                "-I",
                avds,
                source / "avatar.cpp",
                source / "tests/avds.cpp",
                *objects,
                "-o",
                exe,
            ],
            check=True,
        )
        raw = subprocess.check_output([exe])
        clipped = subprocess.check_output([exe, avds / "tests/clipped-rectangles.avbc"])
        assert len(clipped) == 320 * 240 * 2 and zlib.crc32(clipped) == 0x04DFFEC8
    size = 320*196*2
    assert len(raw) == size*3
    checksums = [zlib.crc32(raw[i:i+size]) for i in range(0,len(raw),size)]
    assert checksums == [0x15649440, 0xE154B819, 0xE00D0A70]
    return checksums


def verify_device(port_name, cases, crcs):
    import serial
    from esptool.reset import HardReset
    from expression_cores3 import receive
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = port_name
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)
        restored = None
        for i, want in enumerate(cases):
            if i:
                port.write(b"tap 150 120\n")
                receive(port, "ui-touch: release", 4)
            deadline = time.monotonic()+5
            while time.monotonic()<deadline:
                port.write(b"proof 0 0\n")
                line = receive(port, "ui-proof:", 3)
                crc = int(re.search(r"crc=([0-9a-f]+)",line).group(1),16)
                if want is not None and crc==want:
                    break
                if want is None and crc not in crcs and (restored is None or crc==restored):
                    restored = crc
                    break
            else:
                raise AssertionError((i,want,line))
            print(f"{i=} LCD CRC {crc:08x}",flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port")
    args = cli.parse_args()
    crcs = expected()
    print("AVDS reference", *(f"{crc:08x}" for crc in crcs), flush=True)
    if args.port:
        verify_device(args.port, [*crcs,None,None,*crcs], crcs)
