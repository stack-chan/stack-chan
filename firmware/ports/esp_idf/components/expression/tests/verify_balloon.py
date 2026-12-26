"""Check the rendered Japanese text against the original font and all skin pixels against the source mask."""
import os
import struct
import subprocess
import tempfile
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parents[1]
repo = next((p for p in root.parents if (p / ".git").exists()), root.parents[4])
ref = "c8fc50f1f53cf8df222bc977b4f468d64071687c"


def asset(path):
    rel = f"firmware/host/modules/ui/assets/{path}"
    local = repo / f"firmware/ports/moddable/host/modules/ui/assets/{path}"
    if local.is_file():
        return local.read_bytes()
    return subprocess.check_output(["git", "show", f"{ref}:{rel}"], cwd=repo)


gfx_args = []
if os.environ.get("STACKCHAN_SHAPOGFX_SOURCE"):
    gfx = Path(os.environ["STACKCHAN_SHAPOGFX_SOURCE"])
    gfx_args = [
        "-I",
        gfx / "include",
        "-DSTACKCHAN_SHAPOGFX_UI=1",
        "-DSHAPOGFX_FORMAT_RGB565=1",
        "-DSHAPOGFX2D_LVGL_FONT=0",
        "-DSHAPOGFX2D_TEXT_EFFECT=0",
        "-DSHAPOGFX2D_TRANSFORM=0",
        "-DSHAPOGFX2D_ANTIALIAS=0",
        "-DSHAPOGFX2D_RIG=0",
        *sorted((gfx / "src/gfx2d").glob("*.cpp")),
    ]

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    asm = tmp/"assets.S"
    asm.write_text('.section .rodata\n.global _binary_balloon_bin_start\n_binary_balloon_bin_start:\n'
                   f'.incbin "{root/"balloon.bin"}"\n.section .note.GNU-stack,"",@progbits\n')
    exe = tmp/"balloon"
    subprocess.run(
        [
            "g++",
            "-std=c++17",
            *gfx_args,
            "-Wall",
            "-Wextra",
            "-O2",
            "-I",
            root / "include",
            "-I",
            repo / "firmware/abi/include",
            root / "balloon.cpp",
            root / "tests/balloon.cpp",
            asm,
            "-o",
            exe,
        ],
        check=True,
    )
    output=tmp/"frame.raw"
    subprocess.run([exe,output],check=True)
    image=struct.unpack("<76800H",output.read_bytes())
    # Explicit nine-slice tiling with the asset's four cap regions.
    skin=Image.open(BytesIO(asset("images/bubble.png"))).getchannel("A").crop((0,25,204,53))
    mask=Image.new("L",(288,44))
    for x,w,sx,sw in [(0,24,0,24),(24,240,24,156),(264,24,180,24)]:
        for y,h,sy,sh in [(0,15,0,15),(15,17,15,1),(32,12,16,12)]:
            source=skin.crop((sx,sy,sx+sw,sy+sh))
            for j in range(0,h,sh):
                for i in range(0,w,sw):
                    mask.paste(source.crop((0,0,min(sw,w-i),min(sh,h-j))),(x+i,y+j))
    ink=Image.new("1",mask.size)
    font=ImageFont.truetype(BytesIO(asset("fonts/k8x12.ttf")),12)
    draw=ImageDraw.Draw(ink)
    for i,ch in enumerate("日本語"):
        draw.text((18+i*8,10),ch,font=font,fill=1)
    for y in range(240):
        for x in range(320):
            color=0x3186
            if 16<=x<304 and 184<=y<228:
                pos=(x-16,y-184)
                a=mask.getpixel(pos)//16
                r,g,b=[(base*(15-a)+maximum*a+7)//15 for base,maximum in ((6,31),(12,63),(6,31))]
                color=0 if ink.getpixel(pos) else (r<<11)|(g<<5)|b
            assert image[y*320+x]==color, (x,y,hex(image[y*320+x]),hex(color))
print("Balloon layout, invalid UTF-8/rows, text replacement and all 76,800 RGB565 pixels match")
