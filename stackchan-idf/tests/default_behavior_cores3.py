"""Verify default-behavior startup and Drawer face selection on a USB-connected CoreS3."""

import argparse
import re
import time

import serial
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
            if screen == 3 and not drawer and splash is None:
                splash = ms
            if screen == 0 and splash is not None and face is None:
                face = ms
        if ready and face is not None:
            duration = face - splash
            if not 2500 <= duration <= 4500:
                raise AssertionError(f"Splash visible for {duration} ms, expected about 3 s")
            print(f"{ready}\nLCD startup screen -> face in {duration} ms", flush=True)
            return


def select(port, index):
    def tap(x, y):
        port.write(f"tap {x} {y}\n".encode())

    def presented(screen, drawer):
        for line in events(port, 5):
            m = SCREEN.search(line)
            if m and int(m[2]) == screen and int(m[4]) == drawer:
                print(line, flush=True)
                return

    tap(120, 160)  # Reveal the AppBar even after its inactivity timer.
    tap(300, 22)
    presented(0, 1)
    tap(225, 22)  # First 44-pixel Drawer row opens the face selector.
    presented(3, 0)
    tap(100, 66 + 18 * index)
    presented(0, 0)


def proof(port, oracle, expected=None):
    port.write(b"proof 0 0\n")
    for line in events(port, 5):
        if "ui-proof:" in line:
            design = int(re.search(r"\bdesign=(\d+)", line)[1])
            emotion = int(re.search(r"\bemotion=(\d+)", line)[1])
            result = frame(port, oracle, design if expected is None else expected, emotion, None)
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
        HardReset(port, uses_usb=True)()
        port.reset_input_buffer()
        startup(port)
        initial = proof(port, oracle)
        if initial not in FACE_ROWS:
            raise AssertionError(
                f"Initial design {initial} cannot be restored via the default face list"
            )
        if initial == 2:
            select(port, 0)
            proof(port, oracle, 0)
        select(port, 1)
        proof(port, oracle, 2)
        select(port, FACE_ROWS.index(initial))
        proof(port, oracle, initial)


if __name__ == "__main__":
    main()
