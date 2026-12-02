"""Compile one ImageAvatarPack JSON and its PNG sheets into a C++ ImageAvatarPack initializer."""
import argparse
from itertools import groupby
import json
from pathlib import Path
import struct
from PIL import Image, ImageColor

EMOTIONS = ["NEUTRAL","ANGRY","SAD","HAPPY","SLEEPY","DOUBTFUL","COLD","HOT"]

def compile_pack(pack, assets):
    expressions = list(pack["expressions"])
    mapping = pack.get("emotionMap", {})
    sprites, rows, layers = {}, [], bytearray()
    for name in expressions:
        e = pack["expressions"][name]
        for sprite in [e["head"],e["hands"]["left"],e["hands"]["right"],e["eyes"]["left"],e["eyes"]["right"],e["mouth"]]:
            sheet = sprite.get("blinkFrames") or sprite.get("frames") or {}
            w,h,n = sheet.get("frameWidth",sprite["width"]),sheet.get("frameHeight",sprite["height"]),sheet.get("frameCount",1)
            texture = sheet.get("texture",sprite["texture"])
            key = (texture,sprite.get("color"),w,h,n)
            if key not in sprites:
                im = Image.open(assets / texture).convert("RGBA")
                if im.size != (w*n,h):
                    raise ValueError((texture,im.size,w*n,h))
                tint = ImageColor.getrgb(key[1]) if key[1] else None
                pixels = im.load()
                compressed = []
                for i in range(n):
                    for y in range(h):
                        row = []
                        for x in range(w):
                            r,g,b,a = pixels[i*w+x,y]
                            if tint:
                                r,g,b = tint
                            c = ((r>>3)<<11 | (g>>2)<<5 | b>>3) if a else 0
                            row.append((c,a))
                        compressed.append(b"".join(struct.pack("<HHB",sum(1 for _ in grp),c,a) for (c,a),grp in groupby(row)))
                sprites[key] = len(rows)
                rows.append((w,h,n,compressed))
            layers += struct.pack("<hhH",sprite["x"],sprite["y"],sprites[key])
    header = struct.pack("<4sHHHH8B",b"IAP1",pack["width"],pack["height"],len(expressions),len(rows),
                         *(expressions.index(mapping.get(str(i),mapping.get(e,pack["defaultExpression"]))) for i,e in enumerate(EMOTIONS)))
    descriptors, payload = bytearray(), bytearray()
    start = len(header)+len(layers)+10*len(rows)
    for w,h,n,compressed in rows:
        table = start+len(payload)
        descriptors += struct.pack("<HHHI",w,h,n,table)
        offset = table+4*(len(compressed)+1)
        for row in compressed:
            payload += struct.pack("<I",offset)
            offset += len(row)
        payload += struct.pack("<I",offset)+b"".join(compressed)
    return header+layers+descriptors+payload


def write_header(pack, assets, dest):
    data = compile_pack(pack,assets)
    if len(pack["id"].encode())>=40:
        raise ValueError("id must fit in 39 bytes")
    with dest.open("w",encoding="ascii") as f:
        f.write("stackchan::ImageAvatarPack<%d>{%s,{\n" % (len(data),json.dumps(pack["id"])))
        for i in range(0,len(data),24):
            f.write(",".join(map(str,data[i:i+24]))+",\n")
        f.write("}}\n")


if __name__ == "__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("pack",type=Path)
    cli.add_argument("assets",type=Path)
    cli.add_argument("output",type=Path)
    args=cli.parse_args()
    write_header(json.loads(args.pack.read_text()),args.assets,args.output)
