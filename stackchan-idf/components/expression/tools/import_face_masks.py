"""Pack alpha masks and the three-color glasses texture used by the original FaceView."""
import io
from pathlib import Path
import subprocess

from PIL import Image

root = Path(__file__).resolve().parents[1]
revision = "c8fc50f1f53cf8df222bc977b4f468d64071687c"
base = "firmware/host/modules/ui/assets/images/faces/"
pixels = bytearray()
for name in ("eye", "eyelid", "mouth", "deal-with-it-eyes"):
    path = ("deal-with-it/" if name == "deal-with-it-eyes" else "image-face/moddable-avatar/") + name + ".png"
    png = subprocess.check_output(["git", "show", revision + ":" + base + path], cwd=root)
    image = Image.open(io.BytesIO(png)).convert("RGBA")
    if name == "deal-with-it-eyes":
        pixels.extend(0 if a == 0 else 1 if r == 0 else 2 for r, _, _, a in image.getdata())
    else:
        pixels.extend(image.getchannel("A").tobytes())
parts = ("head-normal", "hand-left-normal", "hand-right-normal", "hand-left-happy", "hand-right-happy",
         "eye-left-normal", "eye-left-happy", "eye-left-sad", "mouth-normal", "mouth-sad", "mouth-angry")
offsets = []
for part in parts:
    path = f"{base}image-avatar/stackchan-demo/stackchan-demo-{part}.png"
    img = Image.open(io.BytesIO(subprocess.check_output(["git", "show", revision + ":" + path], cwd=root)))
    identifier = "".join(word.title() for word in part.split("-"))
    offsets.append(f"constexpr int {identifier} = {len(pixels)};")
    pixels.extend(img.convert("RGBA").getchannel("A").tobytes())
(root / "face_mask_offsets.inc").write_text("\n".join(offsets) + "\n")
(root / "face_masks.bin").write_bytes(pixels)
