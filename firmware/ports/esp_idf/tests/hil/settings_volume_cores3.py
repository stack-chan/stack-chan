"""Test the CoreS3 volume slider, playback and reboot persistence; restore the pre-test NVS image."""

import argparse
import importlib
import sys
import time
from pathlib import Path

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
firmware = importlib.import_module("firmware")


def tap(c, x, y):
    c.send(f"tap {x} {y}")
    c.wait(rf"ui-touch: release x={x} y={y}")


def enter(c):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    c.pixel(170, 205, 0x2125)
    tap(c, 238, 206)
    c.pixel(5, 106, 0x2125)
    tap(c, 160, 106)
    return int(c.wait(r"ui-slider: mounted value=(\d+)")[1])


def run(c):
    initial = enter(c)
    old_crc = c.stable(lambda _: True)[1]
    percent = 25 if initial != 25 else 75
    x = 24 + 272 * percent // 100
    c.send("down 160 124")
    c.send(f"move {x} 124")
    draft_crc = c.stable(lambda crc: crc != old_crc)[1]
    # Power-cycle before release to distinguish the draft from a committed value.
    assert enter(c) == initial
    assert c.stable(lambda _: True)[1] == old_crc
    c.send("down 160 124")
    c.send(f"move {x} 124")
    c.stable(lambda crc: crc == draft_crc)
    c.send(f"up {x} 124")
    audio = c.wait(
        r"ui-audio: gain=(\d+) volume=(\d+) submitted=(\d+) output=(\d+) underruns=(\d+) discarded=(\d+)"
    )
    gain, saved, count, output, underruns, discarded = map(int, audio.groups())
    assert abs(gain**2 - 255**2 * percent / 100) <= 255
    assert saved == percent and count == 1920
    assert output > 0 and underruns == 0 and discarded == 0, audio.groups()
    assert enter(c) == percent
    print(
        f"Volume {initial}% -> draft {percent}% -> reboot {initial}% -> saved {percent}% after reboot; "
        f"tone submitted {count} frames, output {output}, gain {gain}/255, underruns {underruns}",
        flush=True,
    )
    measure_saved_gain(c, percent)


def measure_saved_gain(c, percent):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    c.wait(r"ui-lcd: presented screen=0", 7)
    time.sleep(0.5)
    tap(c, 120, 160)
    c.send("tap 300 22")
    c.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
    time.sleep(0.3)
    for _ in range(2):
        c.send("down 255 210")
        time.sleep(0.1)
        c.send("move 255 20")
        time.sleep(0.1)
        c.send("up 255 20")
        time.sleep(0.1)
    tap(c, 255, 130)
    regular = c.wait(
        r"ui-audio: gain=(\d+) volume=(\d+) submitted=6400 output=(\d+) underruns=(\d+) discarded=0 baseline=(\d+)",
        10,
    )
    applied, actual, played, gaps, baseline = map(int, regular.groups())
    assert (
        actual == percent
        and 0 < applied <= baseline
        and abs(applied**2 - baseline**2 * percent / 100) <= baseline
        and played > 0
        and gaps == 0
    ), regular.groups()
    print(
        f"Saved volume={actual}% baseline={baseline} gain={applied} submitted=6400 output={played} underruns={gaps}",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with firmware.device_lock(args.port), firmware.Device(args.port) as device:
        partition = firmware.partitions(device.read(firmware.TABLE, firmware.SECTOR))["nvs"]
        if partition.type != 1 or partition.subtype != 2:
            raise ValueError("expected a data/nvs partition")
        before = device.read(partition.offset, partition.size)
        try:
            with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
                port.port = args.port
                port.dtr = port.rts = False
                port.open()
                run(Console(port))
        finally:
            if device.read(partition.offset, partition.size) != before:
                device.write(partition.offset, before)
                if device.read(partition.offset, partition.size) != before:
                    raise RuntimeError("Original NVS snapshot did not verify")


if __name__ == "__main__":
    main()
