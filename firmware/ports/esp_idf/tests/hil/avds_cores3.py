"""Verify LCD transfer CRCs for the three original MOD-supplied AVDS presets."""
import argparse
import json
import os
import re
import struct
import subprocess
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def check_presets(avds, exe, engine, tmp):
    oracle = Path(tmp) / ("avds-vm.exe" if os.name == "nt" else "avds-vm")
    subprocess.run(
        ["gcc", "-I", avds, avds / "tests/native-engine.c", engine, "-lm", "-o", oracle],
        check=True,
    )
    for name in ("default_face", "aokko_face", "omega_mouth"):
        packet = (avds / "tests" / (name + ".golden")).read_bytes()
        length, count = struct.unpack_from("<2I", packet)
        context = packet[8:172]
        bytecode = packet[172 : 172 + length]
        source = ROOT.parents[1] / "packages/examples/avatar_dsl" / (name + ".inc")
        assert bytecode == bytes(map(int, re.findall(r"\d+", source.read_text()))), name
        data = struct.pack("<3I", length, 50000, 96) + context + bytecode
        result = json.loads(subprocess.check_output([oracle], input=data))
        assert result["error"] == 0 and len(result["commands"]) == count, name
        offset = 172 + length
        for command in result["commands"]:
            assert tuple(command) == struct.unpack_from("<8i", packet, offset), name
            offset += 32
        path = Path(tmp) / (name + ".avbc")
        path.write_bytes(bytecode)
        frame = subprocess.check_output([exe, path])
        expected = b"".join(
            struct.pack("<H", color) * n for n, color in struct.iter_unpack("<IH", packet[offset:])
        )
        assert len(frame) == 320 * 240 * 2 and frame == expected, name


def expected():
    source = ROOT / "components/expression"
    avds = ROOT.parents[1] / "core/expression/avds"
    with tempfile.TemporaryDirectory() as tmp:
        objects = []
        for name in ["avds-engine", "avds-render", "avds-raster", "avds-raster-standalone"]:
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
        check_presets(avds, exe, objects[0], tmp)
        clipped = subprocess.check_output([exe, avds / "tests/clipped-rectangles.avbc"])
        assert len(clipped) == 320 * 240 * 2 and zlib.crc32(clipped) == 0x04DFFEC8
    size = 320*196*2
    assert len(raw) == size*3
    checksums = [zlib.crc32(raw[i:i+size]) for i in range(0,len(raw),size)]
    assert checksums == [0x4FAC2222, 0x97572F6D, 0xA4111B61]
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
