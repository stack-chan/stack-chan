"""Verify a finite HTTP MP3 track reaches the mixer twice after Wi-Fi connects."""
import argparse
import re
import time
import serial
from esptool.reset import HardReset
from expression_cores3 import receive


def check(port):
    HardReset(port, uses_usb=True)()
    ready = set()
    deadline = time.monotonic() + 45
    while time.monotonic() < deadline:
        line = port.readline().decode(errors="replace")
        for event in ("Wi-Fi address", "Starting installed MOD"):
            if event in line:
                ready.add(event)
        if len(ready) == 2:
            break
    else:
        raise TimeoutError(f"Missing board startup event, observed {ready}")
    for _ in range(2):
        port.write(b"tap 150 120\n")
        receive(port, "ui-touch: release", 5)
        line = receive(port, "voice-render: lease_us=", 35)
        values = dict(re.findall(r"(\w+)=(\d+)", line))
        assert int(values["submitted"]) >= 44100 * 4, line
        assert int(values["output"]) > 0 and int(values["peak"]) > 0, line
        assert int(values["underruns"]) == 0, line
        print(line, flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = cli.parse_args().port
        port.dtr = port.rts = False
        port.open()
        check(port)
