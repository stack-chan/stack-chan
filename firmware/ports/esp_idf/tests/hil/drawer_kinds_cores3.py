"""Verify Drawer choice, swatch and toggle rendering on a USB-connected CoreS3."""

import argparse
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def run(port):
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as conn:
        conn.port = port
        conn.rts = conn.dtr = False
        conn.open()
        HardReset(conn, uses_usb=True)()
        c = Console(conn)
        c.wait(r"mod-boot: ready slot=", 45)

        def frame(name, page=-1, rows=4, same_as=None, changed_from=None):
            limit = time.monotonic() + 8
            while time.monotonic() < limit:
                c.send("panel 0 0")
                match = c.wait(
                    r"ui-panel: crc=(\w+) pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+) "
                    r"scroll=\d+ overlay=1"
                )
                crc = match[1]
                if (
                    tuple(map(int, match.groups()[1:])) == (160 * 240, 160, page, rows)
                    and (same_as is None or crc == same_as)
                    and crc != changed_from
                ):
                    print(name, match[0], flush=True)
                    return crc
                time.sleep(0.15)
            raise AssertionError(f"{name} did not present the expected Drawer state: {match[0]}")

        def tap(y):
            c.send(f"tap 220 {y}")
            c.wait(rf"ui-touch: release x=220 y={y} event=\d+")

        main = frame("main")
        tap(68)
        frame("choice", page=1, rows=3, changed_from=main)
        tap(22)
        frame("back", same_as=main)
        tap(68)
        tap(110)
        chosen = frame("chosen", changed_from=main)
        tap(122)
        frame("swatch", page=2, rows=3, changed_from=chosen)
        tap(110)
        swatch = frame("chosen_swatch", changed_from=chosen)
        c.send("down 220 173")
        c.send("move 227 173")
        c.send("up 227 173")
        c.wait(r"ui-touch: release x=227 y=173 event=0\b")
        frame("unchanged after drag", same_as=swatch)
        tap(173)
        toggled = frame("toggle_on", changed_from=swatch)
        tap(20)
        frame("replaced", changed_from=toggled)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    run(parser.parse_args().port)
