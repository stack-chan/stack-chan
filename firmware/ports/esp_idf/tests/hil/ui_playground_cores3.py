"""Exercise the ordinary ShapoGFX UI Playground and sample colors on a CoreS3 LCD."""

import argparse

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def run(c):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"screen=0 bar=0 drawer=0 apps=1", 45)
    c.send("tap 100 120")
    c.wait(r"screen=0 bar=1 drawer=0 apps=1")
    c.send("tap 254 22")
    c.wait(r"screen=1 .*apps=1")
    c.send("tap 130 74")
    c.wait(r"screen=2 .*id=sample\.ui-playground")
    c.pixel(22, 125, 0x231D)
    c.pixel(146, 219, 0xE75E)
    c.send("down 55 224")
    c.pixel(20, 219, 0x1A7B)
    c.send("move 75 224")
    c.pixel(20, 219, 0x231D)
    c.send("up 75 224")
    c.wait(r"ui-touch: release")
    c.send("tap 100 155")
    c.pixel(22, 155, 0x231D)
    c.pixel(15, 80, 0x08A5)
    c.pixel(15, 80, 0xFFDF)
    c.pixel(146, 219, 0xE75E)
    c.send("tap 55 224")
    c.pixel(30, 104, 0xFFFF)
    c.pixel(1, 55, 0x3A0A)
    c.send("tap 146 219")
    c.pixel(30, 104, 0xFFFF)
    c.pixel(182, 175, 0xE75E)
    c.send("down 220 178")
    c.pixel(182, 175, 0xCEBC)
    c.send("up 220 178")
    c.pixel(30, 104, 0xFFDF)
    c.pixel(146, 219, 0xE75E)
    c.send("tap 160 223")
    c.wait(r"screen=0 .*apps=1 active=0")
    print(
        "UI Playground: selection, toast expiry, pressed colors, cancel, modal isolation and Exit"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=0.25) as port:
        port.port = parser.parse_args().port
        port.dtr = port.rts = False
        port.open()
        run(Console(port))
