"""Build the drawer bitmap subset from Stack-chan's OFL-licensed Noto font."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
import json
import struct
import subprocess

root=Path(__file__).resolve().parents[1]
revision="c8fc50f1f53cf8df222bc977b4f468d64071687c"
font_dir=root.parents[2]/"firmware/host/modules/ui/assets/fonts"
font=ImageFont.truetype(str(font_dir/"StackchanCJK-Regular.ttf"),12)
chars=set(chr(i) for i in range(32,127))
for lang in ("ja","en","zh-CN"):
    path=f"firmware/host/app/strings/{lang}.json"
    catalog=json.loads(subprocess.check_output(["git","show",revision+":"+path],cwd=root))
    chars.update(json.dumps(catalog,ensure_ascii=False))
missing=bytes(font.getmask(chr(0xffff)))
out=bytearray()
for ch in sorted(chars):
    if not ch.isprintable() or ord(ch)>65535 or bytes(font.getmask(ch))==missing:
        continue
    img=Image.new("L",(12,14))
    ImageDraw.Draw(img).text((0,0),ch,font=font,fill=255)
    width=max(1,min(12,round(font.getlength(ch))))
    rows=[sum((img.getpixel((x,y))>=80)<<x for x in range(12)) for y in range(14)]
    out+=struct.pack("<HB14H",ord(ch),width,*rows)
(root/"drawer_font.bin").write_bytes(struct.pack("<H",len(out)//31)+out)
