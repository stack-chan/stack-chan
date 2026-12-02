"""Export speech-balloon nine-slice alpha and the source MOD's Japanese k8x12 glyphs."""
from io import BytesIO
from pathlib import Path
import struct
import subprocess

from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parents[1]
reference = "c8fc50f1f53cf8df222bc977b4f468d64071687c"


def source(name):
    path = "firmware/host/modules/ui/assets/" + name
    return subprocess.check_output(["git", "show", reference + ":" + path])


font = ImageFont.truetype(BytesIO(source("fonts/k8x12.ttf")), 12)
chars = sorted(set(source("fonts/k8x12-chars.txt").decode().strip("\n")))
glyphs = bytearray()
count = 0
for ch in chars:
    if ord(ch) < 32 or ord(ch) > 0xffff:
        continue
    image = Image.new("1", (8, 12))
    ImageDraw.Draw(image).text((0, 0), ch, font=font, fill=1)
    width = max(1, min(8, round(font.getlength(ch))))
    glyphs.extend(struct.pack("<HB", ord(ch), width) + image.tobytes())
    count += 1
assert count > 6000
alpha = Image.open(BytesIO(source("images/bubble.png"))).convert("RGBA").getchannel("A")
assert alpha.size == (408, 53)
# Palette-independent alpha in the same 4-bit format used by Piu masks.
a = alpha.tobytes()
skin = bytes((a[i] & 0xf0) | (a[i + 1] >> 4) for i in range(0, len(a), 2))
(root / "balloon.bin").write_bytes(skin + struct.pack("<H", count) + glyphs)
