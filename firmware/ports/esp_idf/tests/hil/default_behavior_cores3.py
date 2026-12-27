"""Verify default-behavior startup and Drawer face selection on a USB-connected CoreS3."""

import argparse
import re
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset
from expression_cores3 import reference
from face_cores3 import frame

SCREEN = re.compile(r"\((\d+)\) ui-lcd: presented screen=(\d+) bar=(\d+) drawer=(\d+)")
FAILED = re.compile(
    r"Guru Meditation|assert failed|MOD event .* failed|\[trap\]|mod-boot: (reject|recovery)|abort\(\)"
)
FACE_ROWS = [0, 2, 3, 4, 5]


def events(port, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        line = port.readline().decode(errors="replace").strip()
        if FAILED.search(line):
            raise RuntimeError(line)
        if line:
            yield line
    raise TimeoutError("CoreS3 did not present the requested UI before the deadline")


def startup(port):
    splash = face = ready = None
    last_frame_ms = -1
    for line in events(port, 45):
        if "rst:0x" in line:
            splash = face = ready = None
            last_frame_ms = -1
        if "mod-boot: ready slot=" in line:
            ready = line
        m = SCREEN.search(line)
        if m:
            ms, screen, _, drawer = map(int, m.groups())
            if ms < last_frame_ms:
                splash = face = None
            last_frame_ms = ms
            if splash is None:
                if screen != 3 or drawer:
                    raise AssertionError(
                        f"Expected the startup screen in the first LCD frame: {line}"
                    )
                splash = ms
            if screen == 0 and face is None:
                face = ms
        if ready and face is not None:
            duration = face - splash
            if not 2500 <= duration <= 4500:
                raise AssertionError(f"Splash visible for {duration} ms, expected about 3 s")
            print(f"{ready}\nLCD startup screen -> face in {duration} ms", flush=True)
            return


class Drawer(Console):
    def tap(self, x, y):
        self.send(f"tap {x} {y}")
        self.wait(rf"ui-touch: release x={x} y={y} event=\d+")

    def panel(self, page, edge=160):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            self.send("panel 0 0")
            m = self.wait(
                r"ui-panel: crc=(\w+) pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+) scroll=(\d+) overlay=(\d+)"
            )
            if int(m[3]) == edge and int(m[4]) == page and int(m[2]) == 160 * 240:
                assert int(m[7]) == (edge == 160), m[0]
                return m[1], int(m[5]), int(m[6])
        raise AssertionError(f"Drawer page {page} at edge {edge}, last {m[0]}")

    def scroll(self, start, end):
        self.send(f"down 225 {start}")
        self.send(f"move 225 {end}")
        self.send(f"up 225 {end}")
        self.wait(rf"ui-touch: release x=225 y={end} event=\d+")

    def open(self):
        self.tap(120, 160)
        self.tap(300, 22)
        self.panel(-1)

    def close(self):
        self.tap(60, 110)
        self.panel(-1, 321)

    def pick(self, page, row_y, index):
        self.tap(225, row_y)
        _, count, offset = self.panel(page)
        assert index + 1 < count
        y = 44 * (index + 1) + 22
        if y >= 240:
            self.scroll(205, 55)
            _, _, offset = self.panel(page)
        self.tap(225, y - offset)
        return self.panel(-1)[0]


def select(port, index):
    drawer = Drawer(port)
    drawer.open()
    drawer.pick(0, 24, index)
    drawer.close()


def other_controls(port):
    drawer = Drawer(port)
    drawer.open()
    initial, count, scroll = drawer.panel(-1)
    assert scroll == 0
    drawer.tap(225, 24)
    drawer.panel(0)
    drawer.tap(225, 22)  # Back returns to the same list and selected value.
    assert drawer.panel(-1)[0] == initial
    drawer.tap(225, 74)
    drawer.panel(1)
    drawer.scroll(205, 55)
    assert drawer.panel(1)[2] > 0
    drawer.tap(180, 22)
    assert drawer.panel(-1)[0] == initial
    drawer.pick(1, 74, 1)
    drawer.send("proof 0 0")
    drawer.wait(r"ui-proof: .* emotion=3 ")
    drawer.pick(1, 74, 0)
    hand_y = 2 * 52 + 2 * 44 + 22
    drawer.pick(4, hand_y, 2)
    drawer.close()
    drawer.send("proof 0 0")
    drawer.wait(r"ui-proof: .* hand=clap ")
    drawer.open()
    drawer.pick(4, hand_y, 0)
    for _ in range(3):
        drawer.scroll(215, 25)
    light = drawer.panel(-1)[0]
    dark = drawer.pick(count - 1, 215, 1)
    assert dark != light
    assert drawer.pick(count - 1, 215, 0) == light
    drawer.close()


def proof(port, oracle, expected=None):
    port.write(b"proof 0 0\n")
    for line in events(port, 5):
        if "ui-proof:" in line:
            design = int(re.search(r"\bdesign=(\d+)", line)[1])
            result = frame(port, oracle, design if expected is None else expected, None, None)
            print(f"Presented design={result['design']} LCD CRC={result['crc']}", flush=True)
            return int(result["design"])


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--compiler", default="g++")
    args = cli.parse_args()
    with (
        reference(args.compiler) as oracle,
        serial.Serial(port=None, baudrate=115200, timeout=0.2) as port,
    ):
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        port.reset_input_buffer()
        HardReset(port, uses_usb=True)()
        startup(port)
        initial = proof(port, oracle)
        if initial not in FACE_ROWS:
            raise AssertionError(
                f"Initial design {initial} cannot be restored via the default face list"
            )
        try:
            for index, design in enumerate(FACE_ROWS):
                if design != initial:
                    select(port, index)
                    proof(port, oracle, design)
        finally:
            select(port, FACE_ROWS.index(initial))
            proof(port, oracle, initial)
        other_controls(port)


if __name__ == "__main__":
    main()
