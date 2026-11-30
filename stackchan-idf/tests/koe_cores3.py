"""Verify two independent KOE playbacks finish on the CoreS3 speaker."""
import argparse
import re
import serial
from esptool.reset import HardReset
from expression_cores3 import receive

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        receive(port, "Starting installed MOD", 45)
        for _ in range(2):
            port.write(b"tap 150 120\n")
            receive(port, "ui-touch: release", 5)
            line = receive(port, "voice-render: lease_us=", 45)
            print(line, flush=True)
            assert int(re.search(r"write_us=(\d+)", line)[1]) > 0
            assert int(re.search(r"drain_us=(\d+)", line)[1]) > 0
