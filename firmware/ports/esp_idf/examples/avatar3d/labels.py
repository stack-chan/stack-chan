from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

labels = [
    "自動再生",
    "正面",
    "左向き",
    "右向き",
    "上向き",
    "下向き",
    "まばたき",
    "口パク",
    "呼吸",
    "顔の動き",
    "手動",
    "メニュー",
    "顔",
    "手",
    "拍手",
    "考える",
    "じゃんけん",
    "自由に動かす",
    "手を隠す",
    "おまかせ",
    "演出",
    "眉をひそめる",
    "怒る",
    "困る",
    "泣く",
    "ハート",
    "眠い",
    "マイク",
    "読書",
    "ギター",
    "マグカップ",
    "ボンゴ",
    "DJブース",
    "キーボード",
    "左右レバー",
    "ハンドル",
    "カメラ",
    "泡立て器",
    "絵筆",
    "じょうろ",
    "虫眼鏡",
    "通常に戻す",
    "連続再生",
    "再生を停止",
]
with Path("main/labels.hpp").open("w") as out:
    print(
        "#pragma once\nnamespace ui {\nstruct Label { int w,h; const unsigned char* mask; };",
        file=out,
    )
    sizes = []
    for i, text in enumerate(labels):
        font = ImageFont.truetype("C:/Windows/Fonts/YuGothB.ttc", 26 if i == 9 else 22)
        image = Image.new("L", (160, 50))
        ImageDraw.Draw(image).text((2, 0), text, 255, font=font)
        image = image.crop(image.getbbox())
        sizes.append(image.size)
        print(f"inline constexpr unsigned char mask{i}[]={{", file=out)
        for y in range(image.height):
            print(",".join(str(image.getpixel((x, y))) for x in range(image.width)) + ",", file=out)
        print("};", file=out)
    print("inline constexpr Label labels[]={", file=out)
    for i, (w, h) in enumerate(sizes):
        print(f"{{{w},{h},mask{i}}},", file=out)
    print("};\n}", file=out)
