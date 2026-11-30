"""Exercise choice, overlay isolation and Exit on the CoreS3 LCD."""
import argparse

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def run(port):
    def check(command, pattern):
        port.write((command + "\n").encode())
        wait_for(port, pattern)

    HardReset(port, uses_usb=True)()
    wait_for(port, r"screen=0 bar=0 drawer=0 apps=1", 45)
    check("tap 100 120", r"screen=0 bar=1 drawer=0 apps=1")
    check("tap 254 22", r"screen=1 .*apps=1")
    check("tap 130 74", r"screen=2 .*id=sample\.ui-playground")
    check("watch 22 125", r"x=22 y=125 rgb565=231d")
    port.write(b"tap 100 155\n")
    check("watch 22 155", r"x=22 y=155 rgb565=231d")
    port.write(b"tap 55 224\n")
    check("watch 30 104", r"x=30 y=104 rgb565=ffff")
    port.write(b"tap 220 178\n")
    check("watch 30 104", r"x=30 y=104 rgb565=ffdf")
    check("tap 160 223", r"screen=0 .*apps=1 active=0")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = parser.parse_args().port
        port.dtr = port.rts = False
        port.open()
        run(port)
