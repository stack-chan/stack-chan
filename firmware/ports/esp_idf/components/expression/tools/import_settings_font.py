"""Convert the original packaged StackchanCJK-12 font into monochrome LVGL glyph rows."""

import argparse
import struct
from pathlib import Path


def pixels(data, offset):
    def nibble():
        nonlocal offset
        value = (data[offset // 2] >> (4 * (offset % 2))) & 15
        offset += 1
        return value

    while True:
        mode = nibble()
        if mode < 12:
            count = (mode if mode < 8 else mode - 8) + 2
            for _ in range(count):
                yield mode >= 8
        else:
            for _ in range(mode - 11):
                value = nibble()
                if value not in (0, 15):
                    raise ValueError("Expected monochrome RLE4 glyph")
                yield value == 0


def convert(path):
    source = path.read_bytes()
    if source[:4] != b"BMF\x04":
        raise ValueError("Expected packaged BMFont version 4")
    at = 4
    while True:
        kind, length = struct.unpack_from("<BI", source, at)
        at += 5
        if kind == 2 and struct.unpack_from("<HH", source, at) != (14, 12):
            raise ValueError("Unexpected StackchanCJK-12 vertical metrics")
        if kind == 4:
            break
        at += length
    result = bytearray(struct.pack("<H", length // 20))
    for pos in range(at, at + length, 20):
        code, offset, width, height, dx, dy, advance, page, _ = struct.unpack_from(
            "<IIHHhhhBB", source, pos
        )
        if width > 16 or height > 16 or page or code > 0xFFFF:
            raise ValueError(f"Unsupported glyph geometry for U+{code:04X}")
        stream = pixels(source, 2 * (pos + offset))
        rows = [0] * 16
        for row in range(height):
            for col in range(width):
                if next(stream):
                    rows[row] |= 1 << col
        result += struct.pack(
            "<HBbbBB16H", code, advance, dx, 12 - dy - height, width, height, *rows
        )
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument(
        "descriptor", type=Path, help="StackchanCJK-12.bf4 from the original settings-view build"
    )
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    args.output.write_bytes(convert(args.descriptor))
