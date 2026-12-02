"""Compare a presented LCD glyph against the original 12px TTF for each UI route."""

import argparse
import time
from pathlib import Path

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset
from PIL import Image, ImageDraw, ImageFont
from settings_language_cores3 import enter as open_language_list


def glyph(c, text, left, top, foreground, background, *, fallback=False):
    fonts = Path(__file__).resolve().parents[4] / "ports/moddable/host/modules/ui/assets/fonts"
    font = ImageFont.truetype(
        str(fonts / ("StackchanCJK-Regular.ttf" if fallback else "k8x12.ttf")), 12
    )
    mask = Image.new(
        "L" if fallback else "1", (round(font.getlength(text)), 14 if fallback else 12)
    )
    ImageDraw.Draw(mask).text((0, 0), text, font=font, fill=255)
    for y in range(mask.height):
        for x in range(mask.width):
            value = mask.getpixel((x, y))
            ink = value >= 80 if fallback else bool(value)
            c.pixel(left + x, top + y, foreground if ink else background)
    return mask.width


def verify(c, mode):
    if mode == "settings":
        language = open_language_list(c)
        c.send("tap 22 62")
        c.pixel(5, 220, 0xEF7D)
        glyph(c, "<", 20, 56, 0x1082, 0xDEFB)
        title_glyph, x = (("設", 152), ("S", 144), ("置", 162))[language]
        glyph(c, title_glyph, x, 56, 0x1082, 0xFFFF)
        c.send("tap 22 62")
        c.wait(r"ui-lcd: presented screen=0")
        print("PASS settings LCD glyph pixels")
        return
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    if mode == "launcher":
        c.send("tap 100 120")
        c.wait(r"screen=0 bar=1 drawer=0 apps=6")
        glyph(c, ":", 158, 16, 0x1082, 0xFFFF)
        c.send("tap 254 22")
        c.wait(r"screen=1 bar=1 drawer=0 apps=6")
        x = 42
        for char in "A5あ日":
            x += glyph(c, char, x, 68, 0xFFFF, 0x2125)
        for char in "设东":
            x += glyph(c, char, x, 67, 0xFFFF, 0x2125, fallback=True)
        c.send("tap 22 22")
    else:
        c.send("tap 120 150")
        c.send("tap 300 22")
        c.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
        time.sleep(0.25)
        glyph(c, "M", 172, 16, 0xFFFF, 0x2125)
        c.send("tap 280 22")
        c.wait(r"ui-lcd: presented screen=3 bar=\d drawer=0")
        glyph(c, "R", 150, 132, 0x1082, 0xFFFF)
        c.send("tap 160 70")
    c.wait(r"ui-lcd: presented screen=0")
    print("PASS", mode, "LCD glyph pixels")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument(
        "--mode",
        choices=("settings", "launcher", "drawer-screen"),
        required=True,
        help="Install default-behavior, launcher_fixture or drawer-screen respectively",
    )
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        verify(Console(port), args.mode)
