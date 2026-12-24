"""Exercise the ordinary startup and SD retry screens on a CoreS3 with an empty or unavailable SD card."""

import argparse
import sys
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hil"))
from drawer_screen_cores3 import Console
from settings_touch_geometry_cores3 import BG, PRESSED, SURFACE

# Frame CRCs from the production guest and the native ShapoGFX RGB565 renderer.
FRAMES = {
    "empty": {0x069099D9: "en", 0xEA5B4706: "ja", 0xA1D47EF9: "zh-CN"},
    "unavailable": {0x6B78523E: "en", 0x2FC10311: "ja", 0xB178FAEA: "zh-CN"},
}


SPLASH = {0xBC1FE201: "en", 0x156B2A39: "ja", 0x828C42BA: "zh-CN"}


def run(console, expected):
    console.port.reset_input_buffer()
    HardReset(console.port, uses_usb=True)()
    console.wait(r"mod-boot: ready slot=", 45)

    def splash():
        console.pixel(12, 205, SURFACE)
        console.pixel(170, 205, SURFACE)
        console.pixel(160, 205, BG)

    def manager():
        console.pixel(315, 23, SURFACE)
        console.pixel(92, 201, SURFACE)
        console.pixel(12, 205, BG)
        return console.stable(lambda crc: bool(crc), 1800)[1]

    def tap(x, y):
        console.send(f"tap {x} {y}")
        console.wait(rf"ui-touch: release x={x} y={y}")

    _, brand = console.stable(lambda crc: crc in SPLASH, 1500)
    tap(82, 206)
    first = manager()
    if FRAMES[expected].get(first) != SPLASH[brand]:
        raise AssertionError(f"Expected {expected} SD screen, got {first:08x}")
    tap(160, 206)
    time.sleep(0.4)
    assert manager() == first, "Retry did not return to the same SD error"
    tap(20, 20)
    splash()
    tap(82, 206)
    assert manager() == first, "Reopening the SD manager produced a different error"
    tap(20, 20)
    splash()
    tap(238, 206)
    console.pixel(318, 82, SURFACE)
    console.pixel(318, 83, PRESSED)
    tap(20, 20)
    splash()
    start, frame = console.frame()
    while True:
        current, crc = console.frame()
        if crc != frame:
            break
        if current - start > 3500:
            raise AssertionError("Splash did not close after three seconds")
    elapsed = current - start
    if not 2400 <= elapsed <= 3500:
        raise AssertionError(f"Unexpected splash duration {elapsed} ms")
    print(
        f"Splash {brand:08x}, SD {expected} ({SPLASH[brand]}) retry/reopen {first:08x}, "
        f"settings and automatic start {elapsed} ms"
    )


def measure_heap(console, expected, cycles):
    console.port.reset_input_buffer()
    HardReset(console.port, uses_usb=True)()
    console.wait(r"mod-boot: ready slot=", 45)
    _, brand = console.stable(lambda crc: crc in SPLASH, 1600)
    for count in range(cycles + 1):
        console.send("tap 82 206")
        console.stable(lambda crc: FRAMES[expected].get(crc) == SPLASH[brand], 2500)
        console.send("tap 20 20")
        console.stable(lambda crc: crc == brand, 1800)
        if count in (0, cycles // 2, cycles):
            console.send("proof 0 0")
            sample = console.wait(r"ui-heap: free=(\d+) largest=(\d+)")
            print(
                f"After warmup + {count} SD cycles: internal free={sample[1]}, largest={sample[2]}",
                flush=True,
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--expect", choices=FRAMES, required=True)
    parser.add_argument("--heap-cycles", type=int, default=0)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = args.port
        uart.rts = uart.dtr = False
        uart.open()
        run(Console(uart), args.expect)
        if args.heap_cycles > 0:
            measure_heap(Console(uart), args.expect, args.heap_cycles)
