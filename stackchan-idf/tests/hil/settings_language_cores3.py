"""Exercise default-behavior language settings and restore the device's initial language."""

import argparse
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

ROW_Y = (62, 106, 150)
SELECTED = 0x31A7


def tap(c, x, y):
    c.send(f"tap {x} {y}")
    c.wait(rf"ui-touch: release x={x} y={y}")


def enter(c):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    c.pixel(170, 205, 0x2125)
    tap(c, 238, 206)
    c.pixel(5, 194, 0x2125)
    time.sleep(3.2)
    c.pixel(5, 194, 0x2125)
    tap(c, 160, 194)
    c.stable(lambda crc: crc in {0x0AE4CAB2, 0xEF2DA7C8, 0x0C08F33C}, 1500)
    selected = []
    for index, y in enumerate(ROW_Y):
        c.send(f"watch 5 {y}")
        m = c.wait(rf"ui-pixel: presented x=5 y={y} rgb565=([0-9a-f]+)")
        if int(m[1], 16) == SELECTED:
            selected.append(index)
    assert len(selected) == 1, selected
    return selected[0]


def choose(c, index):
    tap(c, 160, ROW_Y[index])
    c.pixel(5, ROW_Y[index], SELECTED)
    return c.stable(lambda _: True)[1]


def run(c):
    original = enter(c)
    changed = (original + 1) % 3
    try:
        crcs = {i: choose(c, i) for i in range(3)}
        assert len(set(crcs.values())) == 3, crcs
        choose(c, changed)
        assert enter(c) == changed
        assert choose(c, changed) == crcs[changed]
        print("Language LCD CRCs", {i: f"{crc:08x}" for i, crc in crcs.items()}, flush=True)
    finally:
        enter(c)
        choose(c, original)
    tap(c, 20, 20)
    c.pixel(5, 194, 0x2125)
    tap(c, 20, 20)
    c.wait(r"ui-lcd: presented screen=0", 5)
    assert enter(c) == original
    tap(c, 20, 20)
    c.pixel(5, 194, 0x2125)
    tap(c, 20, 20)
    c.wait(r"ui-lcd: presented screen=0", 5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        run(Console(port))
