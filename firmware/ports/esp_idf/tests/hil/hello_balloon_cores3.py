"""Read a k8x12 glyph signature from the LCD before and after tapping the ordinary hello_balloon MOD."""

import argparse
from pathlib import Path

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

GREETING = "Hello from a MOD!"


def signature():
    asset = Path(__file__).resolve().parents[2] / "components/expression/balloon.bin"
    data = asset.read_bytes()[408 * 53 // 2 :]
    table = {}
    for index in range(int.from_bytes(data[:2], "little")):
        start = 2 + index * 15
        code = int.from_bytes(data[start : start + 2], "little")
        if 32 <= code < 127:
            table[chr(code)] = (data[start + 2], data[start + 3 : start + 15])
    pixels = {}
    xpos = 34
    for char in GREETING:
        width, rows = table[char]
        sites = [(x, y) for y in range(12) for x in range(width)]

        def ink(glyph, point):
            x, y = point
            return x < glyph[0] and bool(glyph[1][y] & (128 >> x))

        expected = table[char]
        alternatives = [
            g for g in table.values() if any(ink(g, p) != ink(expected, p) for p in sites)
        ]
        while alternatives:
            point = max(
                sites, key=lambda p: sum(ink(g, p) != ink(expected, p) for g in alternatives)
            )
            bit = ink(expected, point)
            pixels[xpos + point[0], 194 + point[1]] = 0 if bit else 0xFFFF
            alternatives = [g for g in alternatives if ink(g, point) == bit]
        xpos += width
    return pixels


def run(console):
    HardReset(console.port, uses_usb=True)()
    console.wait(r"screen=0 bar=0 drawer=0", 45)
    pixels = signature()
    for attempt in range(2):
        if attempt:
            console.send("tap 125 115")
            console.wait(r"ui-touch: release x=125 y=115")
        for (x, y), color in pixels.items():
            console.pixel(x, y, color)
    print(
        f"{len(pixels)} ink and background samples matched '{GREETING}' before and after a face tap"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = parser.parse_args().port
        uart.dtr = uart.rts = False
        uart.open()
        run(Console(uart))
