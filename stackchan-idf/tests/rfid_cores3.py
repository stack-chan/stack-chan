"""Exercise the preinstalled RFID MOD's polling menu over a CoreS3 USB touch console."""

import argparse
import re
import time

import serial
from default_behavior_cores3 import Drawer
from esptool.reset import HardReset


class Reader:
    """Keep RFID diagnostics that arrive while a Drawer operation is waiting for its LCD."""

    def __init__(self, serial_port):
        self.port = serial_port
        self.events = []

    def __getattr__(self, name):
        return getattr(self.port, name)

    def readline(self):
        line = self.port.readline()
        match = re.search(rb"\((\d+)\) rfid: (reader ready|stopped samples)=(\d+)", line)
        if match:
            self.events.append((int(match[1]), match[2].decode(), int(match[3])))
        return line


def select(drawer, index):
    drawer.tap(225, 22)
    _, rows, _ = drawer.panel(0)
    assert rows == 4, f"Expected Back, OFF, 250 ms and 1000 ms, found {rows} rows"
    drawer.tap(225, 44 * (index + 1) + 22)
    return drawer.panel(-1)[0]


def next_event(drawer, index, expected):
    events = drawer.port.events
    while len(events) <= index:
        drawer.wait(r"rfid: (?:reader ready|stopped samples)=")
    ms, name, value = events[index]
    assert name == expected, events[index]
    return ms, value


def run(drawer):
    drawer.wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", 55)
    drawer.send("proof 0 0")
    if drawer.wait(r"ui-proof: .*?bar=(\d)")[1] == "0":
        drawer.tap(120, 160)
    drawer.tap(300, 22)
    off_crc, rows, _ = drawer.panel(-1)
    assert rows == 3 and not drawer.port.events, "RFID polling must start OFF"
    select(drawer, 1)
    for event, period, next_index in ((0, 250, 2), (2, 1000, 0)):
        start, ready = next_event(drawer, event, "reader ready")
        assert ready == 1, "ST25R3916 did not open"
        time.sleep(5.15)
        crc = select(drawer, next_index)
        stop, count = next_event(drawer, event + 1, "stopped samples")
        elapsed = stop - start
        print(f"{period} ms selected, {count} successful polls in {elapsed} ms", flush=True)
        # Allow 50 ms of scheduling jitter per period and an incomplete final poll.
        assert elapsed / (period + 50) - 1 <= count <= elapsed / period + 1
    assert crc == off_crc, "Drawer did not return to its initial OFF selection"
    try:
        drawer.wait(r"rfid: (?:reader ready|stopped samples)=", 2.2)
    except TimeoutError:
        pass
    assert len(drawer.port.events) == 4, "RFID reopened after selecting OFF"
    drawer.close()
    print("Reader stopped and Drawer closed", flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    args = cli.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        try:
            run(Drawer(Reader(port)))
        except BaseException:
            HardReset(port, uses_usb=True)()
            raise
