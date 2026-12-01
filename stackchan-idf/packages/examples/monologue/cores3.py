"""Run the ordered thirty-line monologue acceptance MOD on an installed USB test host."""

import argparse
import json
import re
import time
from pathlib import Path

import serial
from esptool.reset import HardReset


def run(port, reference):
    from hashlib import sha256

    rows = []

    def wait(wire, pattern, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                if not wire.is_open:
                    wire.open()
                line = wire.readline().decode(errors="replace").strip()
            except (OSError, serial.SerialException):
                wire.close()
                time.sleep(0.12)
                continue
            if re.search(
                r"Guru Meditation|\[trap\]|mod-boot: reject|abort\(\)|assert failed", line
            ):
                raise RuntimeError(line)
            if match := re.search(pattern, line):
                return match
        raise TimeoutError(pattern)

    with serial.Serial(port=None, baudrate=115200, timeout=0.1) as wire:
        wire.port = port
        wire.dtr = wire.rts = False
        wire.open()
        wire.reset_input_buffer()
        HardReset(wire, uses_usb=True)()
        ready = wait(wire, r"mod-boot: ready slot=(mod_[ab]) generation=(\d+)", 40)
        print("ready", ready.group(1), ready.group(2), flush=True)
        rows_expected = [
            line.split("\t") for line in reference.read_text(encoding="utf8").splitlines()
        ]
        assert len(rows_expected) == 30
        for i, (ordinal, line, expected_frames) in enumerate(rows_expected, 1):
            assert i == int(ordinal)
            wire.write(b"tap 120 160\n")
            wait(wire, r"ui-touch: release x=120 y=160 event=1(?:\D|$)", 6)
            measured = wait(
                wire,
                r"voice-render: lease_us=(\d+) .*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
                45,
            )
            duration, submitted, output, peak, underruns = map(int, measured.groups())
            print(
                json.dumps(
                    dict(
                        line=i,
                        text_sha256=sha256(line.encode()).hexdigest(),
                        lease_us=duration,
                        submitted=submitted,
                        output=output,
                        peak=peak,
                        underruns=underruns,
                    )
                ),
                flush=True,
            )
            assert (
                submitted == int(expected_frames) > 0
                and output == submitted * 2
                and peak > 0
                and underruns == 0
            ), (
                i,
                measured[0],
            )
            rows.append((submitted, output))
    print(
        "PASS",
        len(rows),
        "submitted",
        sum(x[0] for x in rows),
        "output",
        sum(x[1] for x in rows),
        flush=True,
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--reference", type=Path, required=True)
    args = parser.parse_args()
    run(args.port, args.reference)
