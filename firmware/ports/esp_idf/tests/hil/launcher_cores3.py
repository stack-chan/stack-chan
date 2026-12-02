"""Verify tests/launcher_fixture.cpp with the CoreS3 touch console and LCD transfer buffer."""

import argparse
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def verify(port):
    c = Console(port)
    c.wait(r"mod-boot: ready slot=", 45)
    c.wait(r"screen=0 bar=0 drawer=0 apps=6", 12)
    c.send("tap 100 120")
    c.wait(r"screen=0 bar=1 drawer=0 apps=6")
    c.pixel(248, 16, 0xFFFF)
    c.pixel(236, 16, 0x2125)
    for x, sample_x in ((254, 236), (298, 280)):
        c.send(f"down {x} 22")
        c.pixel(sample_x, 16, 0x31A7)
        c.send(f"move {x + 8} 22")
        c.pixel(sample_x, 16, 0x31A7)
        c.send(f"move {x + 9} 22")
        c.pixel(sample_x, 16, 0x2125)
        c.send(f"up {x} 22")
        c.wait(rf"ui-touch: release x={x} y=22 event=0\b")
    c.send("down 274 22")
    c.send("move 280 22")
    c.send("up 280 22")
    c.wait(r"screen=1 bar=1 drawer=0 apps=6")
    c.pixel(1, 51, 0x1082)
    c.pixel(1, 52, 0x2125)
    c.pixel(14, 73, 0xFFFF)
    c.pixel(17, 73, 0x1082)
    c.pixel(1, 95, 0x31A7)
    c.pixel(1, 232, 0x1082)
    c.send("down 100 72")
    c.pixel(1, 72, 0x31A7)
    c.send("move 109 72")
    c.pixel(1, 72, 0x2125)
    c.send("move 100 72")
    c.send("up 100 72")
    c.wait(r"ui-touch: release x=100 y=72 event=0\b")
    c.send("down 100 235")
    c.send("move 100 105")
    c.send("up 100 105")
    c.wait(r"ui-touch: release x=100 y=105 event=0\b")
    c.pixel(14, 73, 0xFFFF)
    c.send("down 110 210")
    time.sleep(0.12)
    c.send("move 110 90")
    time.sleep(0.12)
    c.send("up 110 90")
    c.pixel(1, 231, 0x31A7)
    c.pixel(20, 209, 0xFFFF)
    c.send("down 130 190")
    c.pixel(1, 190, 0x31A7)
    c.send("move 130 182")
    c.pixel(1, 190, 0x31A7)
    c.send("up 130 182")
    c.wait(r"screen=2 .*id=sample\.stackchan-jump")
    c.pixel(64, 206, 0x6312)
    c.pixel(64, 151, 0xF79B)
    c.send("down 118 135")
    c.wait(r"x=64 y=151 rgb565=6312")
    c.pixel(64, 206, 0xF79B)
    c.send("up 118 135")
    c.wait(r"x=64 y=206 rgb565=6312")
    c.send("tap 22 22")
    c.wait(r"screen=0 bar=1 drawer=0 apps=6 active=0")
    c.pixel(248, 16, 0xFFFF)
    c.send("tap 254 22")
    c.wait(r"screen=1 bar=1 drawer=0 apps=6")
    c.pixel(14, 73, 0xFFFF)
    c.send("tap 22 22")
    c.wait(r"screen=0 bar=1 drawer=0 apps=6 active=0")
    print(
        "PASS AppBar press/cancel, camera icon, 9px cancel, margin drag, list clipping/scroll, "
        "8px cross-row JUMP launch, airborne/landed, Back, reopen"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as device:
        device.port = args.port
        device.dtr = device.rts = False
        device.open()
        HardReset(device, uses_usb=True)()
        verify(device)
