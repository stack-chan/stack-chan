"""Exercise the light MOD's Drawer and verify acknowledged head LED updates."""

import argparse
import hashlib
import sys
import time
from pathlib import Path

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import firmware
import mod


def exercise(port, target, generation, trace):
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as connection:
        connection.port = port
        connection.rts = connection.dtr = False
        connection.open()
        HardReset(connection, uses_usb=True)()
        console = Console(connection)
        console.wait(rf"mod-boot: ready slot={target} generation={generation}\b", 45)
        time.sleep(2)
        console.send("proof 0 0")
        state = console.wait(r"ui-proof: crc=\w+ .*?bar=(\d)")
        if state[1] == "0":
            console.send("tap 120 150")
            console.wait(r"screen=0 bar=1 drawer=0")
        console.send("tap 300 22")
        console.wait(r"screen=0 bar=1 drawer=1")
        console.pixel(280, 230, 0x2125)
        sequence = [
            (0, 0, "f800"),
            (0, 0, "07e0"),
            (1, 0, "0000"),
            (2, 3, "[0-9a-f]{4}"),
            (0, 0, "001f"),
            (0, 0, "f800"),
        ]
        for row, mode, color in sequence:
            console.send(f"tap 280 {22 + row * 44}")
            if trace:
                ack = console.wait(
                    rf"led-proof: mode={mode} phase=\d+ first={color} start=0 end=12"
                )
                print(ack[0], flush=True)
            else:
                time.sleep(0.3)
        console.send("tap 82 180")
        console.wait(r"screen=0 bar=1 drawer=0")


def run(args):
    images = [mod.unpack(p.read_bytes())[0] for p in (args.package, args.trace_package)]
    with firmware.device_lock(args.port), firmware.Device(args.port) as dev:
        slots = dev.slots()
        previous = mod.boot_selection(args.port)
        if not previous:
            raise ValueError("An active MOD is required for restoration")
        gens = [mod.inspect_slot(dev.read, s.offset) for s in slots]
        idx, generation = mod.update_slot(gens, previous)
        slot = slots[idx]
        if args.backup.exists():
            backup = args.backup.read_bytes()
            if len(backup) != slot.size:
                raise ValueError("Backup size differs from the inactive slot")
            dev.command("verify_flash", hex(slot.offset), str(args.backup))
        else:
            backup = b"".join(
                dev.read(slot.offset + i, min(65536, slot.size - i))
                for i in range(0, slot.size, 65536)
            )
            with args.backup.open("xb") as saved:
                saved.write(backup)
        print(
            "Inactive slot backup",
            slot.name,
            hashlib.sha256(backup).hexdigest(),
            flush=True,
        )
        try:
            for image, trace in zip(images, (False, True), strict=True):
                dev.write(slot.offset, mod.package(image, generation))
                exercise(args.port, slot.name, generation, trace)
        finally:
            dev.write(slot.offset, backup)
            restored = mod.boot_selection(args.port)
            if restored != previous:
                raise RuntimeError(f"Expected {previous}; booted {restored}")
            print("Restored", restored, flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--package", type=Path, required=True)
    cli.add_argument("--trace-package", type=Path, required=True)
    cli.add_argument(
        "--backup",
        type=Path,
        required=True,
        help="New local backup file or an existing verified inactive-slot image",
    )
    run(cli.parse_args())
