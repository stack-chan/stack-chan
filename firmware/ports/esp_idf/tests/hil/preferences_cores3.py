"""Verify typed preferences across two CoreS3 boots using the installed test MOD."""
import argparse

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def open_preferences(port):
    for command, expected in [
        (b"tap 100 120\n", "screen=0 bar=1"),
        (b"tap 254 22\n", "screen=1 bar=1"),
    ]:
        port.write(command)
        wait_for(port, expected)
    port.write(b"tap 130 74\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = parser.parse_args().port
        port.dtr = port.rts = False
        port.open()
        # Installation may already have booted the MOD and written the first values.
        for _ in range(3):
            HardReset(port, uses_usb=True)()
            wait_for(port, "screen=0 bar=0 drawer=0 apps=1", 45)
            open_preferences(port)
            result = wait_for(port, "id=preference-check view=(written|verified after reset)")
            if result and "verified after reset" in result:
                return
        raise AssertionError("Persistent values were never verified after a reboot")


if __name__ == "__main__":
    main()
