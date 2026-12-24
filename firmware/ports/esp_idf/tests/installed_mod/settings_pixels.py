"""Compare the default MOD's ShapoGFX frames with the original Piu settings and k8x12 UI."""

import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

# Rotation 0, volume 50%, selected language equal to the current locale.
XS_LAYOUT = {
    "en": {
        "menu": "1b3b114d",
        "volume": "9b47ae10",
        "language": "54c92df6",
        "timezone": "115fc916",
    },
    "ja": {
        "menu": "ed3411bf",
        "volume": "91df1bde",
        "language": "b100408c",
        "timezone": "cd3263da",
    },
    "zh-CN": {
        "menu": "a3eb9381",
        "volume": "e29b6e47",
        "language": "de72c149",
        "timezone": "7afd3a79",
    },
}
K8_FULL = {
    "en": {
        "menu": "1b3b114d",
        "volume": "9b47ae10",
        "language": "0ae4cab2",
        "timezone": "115fc916",
    },
    "ja": {
        "menu": "ed3411bf",
        "volume": "91df1bde",
        "language": "ef2da7c8",
        "timezone": "cd3263da",
    },
    "zh-CN": {
        "menu": "d3a6e463",
        "volume": "4cdcefb0",
        "language": "0c08f33c",
        "timezone": "8686b8ec",
    },
}


# The Japanese splash and card-error also match the original Piu framebuffer.
STARTUP = {
    "ja": {"splash": "156b2a39", "card-error": "2fc10311", "card-empty": "ea5b4706"},
    "en": {"splash": "bc1fe201", "card-error": "6b78523e", "card-empty": "069099d9"},
    "zh-CN": {"splash": "828c42ba", "card-error": "b178faea", "card-empty": "a1d47ef9"},
}


def layout_crc(frame, locale, page):
    if len(frame) != 320 * 240 * 2:
        raise ValueError("Expected a 320x240 RGB565 frame")
    # Original zh-CN uses StackchanCJK even for characters present in k8x12.
    # Original en/ja render a question mark for the first simplified Chinese glyph.
    rectangles = []
    if locale == "zh-CN":
        rectangles.append((48, 0, 260, 40))
        if page == "volume":
            rectangles.extend(((16, 58, 288, 28), (16, 166, 288, 40)))
        elif page == "timezone":
            rectangles.extend(((42, 40, 270, 140), (50, 188, 254, 44)))
        else:
            rectangles.append((42, 40, 270, (4 if page == "menu" else 3) * 44))
    elif page == "language":
        rectangles.append((42, 128, 60, 44))
    layout = bytearray(frame)
    for left, top, width, height in rectangles:
        for y in range(top, top + height):
            start = (y * 320 + left) * 2
            layout[start : start + 2 * width] = bytes(2 * width)
    return f"{zlib.crc32(layout):08x}"


def check(guest, renderer, package):
    with tempfile.TemporaryDirectory() as temp:
        for locale, screens in XS_LAYOUT.items():
            subprocess.run([guest, package, temp, locale], check=True)
            for page, expected in (screens | STARTUP[locale]).items():
                path = Path(temp) / "frame.565"
                subprocess.run(
                    [renderer, "--settings-frame", Path(temp) / page, locale, path], check=True
                )
                frame = path.read_bytes()
                full = f"{zlib.crc32(frame):08x}"
                if page in STARTUP[locale]:
                    if full != expected:
                        raise AssertionError(f"{locale} {page}: {full} != {expected}")
                    print(f"{locale} {page}: full RGB565 frame {full}")
                    continue
                actual = layout_crc(frame, locale, page)
                if actual != expected:
                    raise AssertionError(f"{locale} {page}: {actual} != XS {expected}")
                if full != K8_FULL[locale][page]:
                    raise AssertionError(
                        f"{locale} {page}: {full} != k8x12 {K8_FULL[locale][page]}"
                    )
                print(f"{locale} {page}: XS layout {actual}, full k8x12 frame {full}")


if __name__ == "__main__":
    check(*sys.argv[1:])
