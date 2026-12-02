"""Extract the two tinted note masks used by the original WebRadio MOD."""
from pathlib import Path
from PIL import Image
import io
import subprocess

root = Path(__file__).resolve().parents[1]
rev = "33630c3411d0acc4feace1168f4ffb4eac99e41e"
path = "firmware/host/modules/ui/assets/images/emoticon.png"
sheet = Image.open(io.BytesIO(subprocess.check_output(["git","show",rev+":"+path], cwd=root)))
masks = []
for variant in (1, 2):
    mask = sheet.crop((variant*32,128,(variant+1)*32,160)).getchannel("A").tobytes()
    masks.append("{\n" + "".join("    " + ",".join(map(str,mask[i:i+32])) + ",\n" for i in range(0,1024,32)) + "}")
(root / "music_notes.inc").write_text("constexpr uint8_t musicNotes[2][1024] = {\n" + ",\n".join(masks) + "\n};\n")
