"""Run a read-only servo probe on one CoreS3 and restore its previous firmware."""

import argparse
import json
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent), str(HERE.parents[2] / "tools")]


def observe(port):
    import serial
    from esptool.reset import HardReset

    observations = []
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as wire:
        wire.port = port
        wire.dtr = wire.rts = False
        wire.open()
        wire.reset_input_buffer()
        HardReset(wire, uses_usb=True)()
        deadline = time.monotonic() + 40
        while time.monotonic() < deadline:
            try:
                if not wire.is_open:
                    wire.open()
                line = wire.readline().decode(errors="replace").strip()
            except (OSError, serial.SerialException):
                wire.close()
                time.sleep(0.1)
                continue
            if "neck-read:" not in line:
                continue
            print(line, flush=True)
            observations.append(line)
            if "done " in line:
                return observations
    raise RuntimeError("Read-only probe did not confirm power-off")


def main():
    import firmware
    import mod
    import run as pair
    from transport import Rom, dpapi

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--backup", type=Path, required=True)
    parser.add_argument(
        "--previous-backup",
        type=Path,
        help="Existing six-region backup from this board; used as verified read hints",
    )
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--image", type=Path)
    group.add_argument("--restore", action="store_true")
    args = parser.parse_args()
    with Rom(args.port) as dev:
        if args.restore:
            pair.restore(dev, args.backup, firmware, mod)
            return
        if args.backup.exists():
            raise ValueError("Use a new backup directory for each run")
        image = args.image.read_bytes()
        if not image:
            raise ValueError("Empty application image")
        table = dev.read(firmware.TABLE, firmware.SECTOR)
        parts = firmware.partitions(table)
        if len(image) > parts["factory"].size:
            raise ValueError("Image exceeds the factory partition")
        if args.previous_backup:
            previous = json.loads((args.previous_backup / "record.json").read_text())
            pair.layout(dev, previous, firmware)
            for name in pair.REGIONS:
                dev.hints[parts[name].offset] = dpapi(
                    (args.previous_backup / (name + ".dpapi")).read_bytes(), False
                )
        dev.detach()
        pair.snapshot(dev, args.backup, table, None, firmware, mod)
        try:
            dev.write_many([(parts["factory"].offset, image)])
            dev.detach()
            observations = observe(args.port)
            (args.backup / "observations.txt").write_text(
                "\n".join(observations) + "\n", encoding="utf8"
            )
            if (
                "ok=1 rail_off=1" not in observations[-1]
                or sum("sample=" in row for row in observations) != 6
            ):
                raise RuntimeError("Incomplete servo register readings")
        finally:
            pair.restore(dev, args.backup, firmware, mod)


if __name__ == "__main__":
    main()
