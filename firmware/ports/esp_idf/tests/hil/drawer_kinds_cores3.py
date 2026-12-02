"""Compare the optional drawer_kinds test MOD's right 160x240 pixels to the XS drawer."""

import argparse
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

# Original Piu on the m5stack simulator, 320x240 rotation 0, English labels.
XS = {
    "main": "b8d02fc1",
    "choice": "00047828",
    "back": "b8d02fc1",
    "chosen": "becee52f",
    "swatch": "a4862479",
    "chosen_swatch": "8119228b",
    "toggle_on": "e61d0b40",
    "replaced": "a8f2407e",
}


def run(port):
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as conn:
        conn.port = port
        conn.rts = conn.dtr = False
        conn.open()
        HardReset(conn, uses_usb=True)()
        c = Console(conn)
        c.wait(r"mod-boot: ready slot=", 45)

        def frame(name):
            limit = time.monotonic() + 8
            while time.monotonic() < limit:
                c.send("panel 0 0")
                match = c.wait(
                    r"ui-panel: crc=(\w+) pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+)"
                )
                if int(match[3]) == 160 and match[1] == XS[name] and int(match[2]) == 160 * 240:
                    print(name, match[0], flush=True)
                    return
                time.sleep(0.15)
            raise AssertionError(f"{name} expected XS {XS[name]}, last frame {match[0]}")

        def tap(y):
            c.send(f"tap 220 {y}")
            c.wait(rf"ui-touch: release x=220 y={y} event=\d+")

        frame("main")
        tap(68)
        frame("choice")
        tap(22)
        frame("back")
        tap(68)
        tap(110)
        frame("chosen")
        tap(122)
        frame("swatch")
        tap(110)
        frame("chosen_swatch")
        c.send("down 220 173")
        c.send("move 227 173")
        c.send("up 227 173")
        c.wait(r"ui-touch: release x=227 y=173 event=0\b")
        frame("chosen_swatch")
        tap(173)
        frame("toggle_on")
        tap(20)
        frame("replaced")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    run(parser.parse_args().port)
