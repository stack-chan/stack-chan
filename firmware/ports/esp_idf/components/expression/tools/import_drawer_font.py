"""Build the drawer bitmap subset from Stack-chan's OFL-licensed Noto font."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
import argparse
import hashlib
import io
import json
import struct
import subprocess
import urllib.request

root=Path(__file__).resolve().parents[1]
revision="c8fc50f1f53cf8df222bc977b4f468d64071687c"
font_dir = root.parents[4] / "firmware/ports/moddable/host/modules/ui/assets/fonts"
font=ImageFont.truetype(str(font_dir/"StackchanCJK-Regular.ttf"),12)
chars=set(chr(i) for i in range(32,127))
chars.update("ミニアプリがありません会話情報会話を開始会話回数戻る：ｽﾀｯｸﾁｬﾝ JUMP")
chars.update("番組エピソード取得中失敗更新一時停止再生前へ戻る次へなしラジオ再生エラー")
for lang in ("ja","en","zh-CN"):
    path=f"firmware/host/app/strings/{lang}.json"
    catalog=json.loads(subprocess.check_output(["git","show",revision+":"+path],cwd=root))
    chars.update(json.dumps(catalog,ensure_ascii=False))
missing=bytes(font.getmask(chr(0xffff)))
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("--noto-source",type=Path,help="Local copy of the original Noto Sans SC variable font")
args=parser.parse_args()
if args.noto_source:
    source=args.noto_source.read_bytes()
else:
    url="https://raw.githubusercontent.com/notofonts/noto-cjk/Sans2.004/Sans/Variable/TTF/Subset/NotoSansSC-VF.ttf"
    with urllib.request.urlopen(url,timeout=60) as response:
        source=response.read()
if hashlib.sha256(source).hexdigest()!="d68bafcb48a2707749396aa12bbbd833cb70401f3a9a689fd2902c7e0d295964":
    raise ValueError("Unexpected Noto Sans SC source")
full=ImageFont.truetype(io.BytesIO(source),12)
full.set_variation_by_axes([400])
out=bytearray()
for ch in sorted(chars):
    if not ch.isprintable() or ord(ch)>65535:
        continue
    face=full if bytes(font.getmask(ch))==missing else font
    img=Image.new("L",(12,14))
    ImageDraw.Draw(img).text((0,0),ch,font=face,fill=255)
    width=max(1,min(12,round(face.getlength(ch))))
    rows=[sum((img.getpixel((x,y))>=80)<<x for x in range(12)) for y in range(14)]
    out+=struct.pack("<HB14H",ord(ch),width,*rows)
(root/"drawer_font.bin").write_bytes(struct.pack("<H",len(out)//31)+out)
