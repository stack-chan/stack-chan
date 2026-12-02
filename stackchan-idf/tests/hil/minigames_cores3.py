"""Verify launcher order, lane changes and face restoration on the CoreS3 LCD."""
import argparse

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def run(port):
    def check(command, pattern):
        port.write((command + "\n").encode())
        wait_for(port, pattern)

    HardReset(port, uses_usb=True)()
    wait_for(port, r"screen=0 bar=0 drawer=0 apps=2", 45)
    check("tap 100 120", r"screen=0 bar=1 drawer=0 apps=2")
    check("tap 254 22", r"screen=1 .*apps=2")
    check("tap 130 118", r"screen=2 .*id=sample\.stackchan-jump")
    check("tap 22 22", r"screen=0 .*apps=2 active=0")
    check("tap 254 22", r"screen=1 .*apps=2")
    check("tap 130 74", r"screen=2 .*id=sample\.stackchan-catch")
    check("watch 160 218", r"x=160 y=218 rgb565=31c6")
    port.write(b"tap 160 150\ntap 35 150\n")
    check("watch 52 218", r"x=52 y=218 rgb565=31c6")
    check("watch 160 218", r"x=160 y=218 rgb565=b5f3")
    check("tap 22 22", r"screen=0 .*apps=2 active=0")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = parser.parse_args().port
        port.dtr = port.rts = False
        port.open()
        run(port)
