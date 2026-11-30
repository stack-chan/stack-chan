"""Verify CoreS3 power, head touch, and IMU sampling with the input_check MOD and USB touch console."""
import argparse

import serial
from esptool.reset import HardReset

from appbar_cores3 import wait_for


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        wait_for(port, r"screen=0 bar=0 drawer=0 apps=1", 45)
        for x, y, expected in [
            (100, 120, r"screen=0 bar=1 drawer=0 apps=1"),
            (254, 22, r"screen=1 bar=1 drawer=0 apps=1"),
            (130, 74, r"id=input-check view=Power Si12T BMI270 stop restart OK"),
            (22, 22, r"screen=0 bar=1 drawer=0 apps=1 active=0"),
        ]:
            port.write(f"tap {x} {y}\n".encode())
            wait_for(port, expected, 40)


if __name__ == "__main__":
    main()
