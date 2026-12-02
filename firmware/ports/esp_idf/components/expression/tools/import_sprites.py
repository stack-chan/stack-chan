"""Rebuild the native tables and sprites.bin from the authored Stack-chan atlases."""
from pathlib import Path
from io import BytesIO
import re
import subprocess
import struct
import json
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
HANDS = "c8fc50f1f53cf8df222bc977b4f468d64071687c"
EFFECTS = "b994b06ca4279bc69daeba40fe60b1b082f9b672"
UI = "firmware/host/modules/ui/"
MOD = "firmware/mods/examples/hand_props/"


def source(commit, path):
    return subprocess.check_output(["git", "show", f"{commit}:{path}"], cwd=ROOT)


def image(commit, path):
    return Image.open(BytesIO(source(commit, path))).convert("RGBA")


def indexed(commit, paths):
    layers = [image(commit, path).getchannel("A") for path in paths]
    result = Image.new("L", layers[0].size)
    for i, layer in enumerate(layers):
        result.paste(i+1, mask=layer.point(lambda a: 255 if a >= 128 else 0))
    return result


def rgb565(rgb):
    return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31)


# Each row is a length-prefixed sequence of nontransparent (x, run, tint) spans.
# The row offsets let an LCD strip start in the middle of a sprite.
data = bytearray()
tables = []
def sprite(atlas, x, y, width, height):
    pixels = atlas.crop((x, y, x+width, y+height)).tobytes()
    rows = bytearray()
    offsets = []
    for row in range(height):
        offsets.append(len(rows))
        scan = pixels[row*width:(row+1)*width]
        for run in re.finditer(rb"([^\0])\1*", scan):
            rows.extend((run.start(), len(run[0]), run[0][0]))
    offsets.append(len(rows))
    start = len(data)
    data.extend(struct.pack(f"<{len(offsets)}H", *offsets))
    data.extend(rows)
    return f"{{{start}, {width}, {height}}}"


def array(kind, name, entries):
    tables.append(f"constexpr {kind} {name}[] = {{\n    " + ",\n    ".join(entries) + "\n};\n")


base = UI+"components/hands/assets/hands-"
atlas = indexed(HANDS, [base+"outer-mask.png", base+"inner-mask.png"])
array("Sprite", "hands", [sprite(atlas, x*88,y*88,88,88) for y in range(10) for x in range(8)])

layers = ["color-outline", "color-fill", "color-accent", "outer-mask", "inner-mask"]
atlas = indexed(HANDS, [f"{MOD}assets/hand-props-{layer}.png" for layer in layers])
meta = source(HANDS, MOD+"sprites.ts").decode()
props = []
for block in re.finditer(r"^  '?([\w-]+)'?: \{(.*?)^  \},", meta, re.M|re.S):
    name, body = block.groups()
    x, y, width, height = [int(re.search(rf"\b{k}: (\d+)",body)[1]) for k in ["x","y","width","height"]]
    colors = [str(rgb565(int(code,16))) for code in re.findall(r"'#(\w{6})'", body)]
    steps, duration = [], 0
    for sx, sy, hold in re.findall(r"sourceX: (\d+), sourceY: (\d+), holdMs: (\d+)",body):
        duration += int(hold)
        steps.append("{"+sprite(atlas,int(sx),int(sy),width,height)+f", {duration}"+"}")
    key = name.replace("-","_")
    array("PropStep", key, steps)
    props.append(f'{{"{name}", {{{x},{y}}}, {{{", ".join(colors)}}}, {key}, {len(steps)}}}')
array("Prop", "props", props)

# Execute the pinned, pure drawer drawing routine against a rectangle recorder.
controls = source(HANDS, UI+"components/foundation/controls.ts").decode()
recipes = controls[controls.index("function drawSteps("):controls.index("export const IconView")]
recipes = recipes.replace(": PiuPort","").replace(": string","").replace(": IconName","")
recipes = recipes.replace(": readonly [number, number][]","").replace(" as const","")
names = re.findall(r"'([a-z]+)'", controls.split("export type IconName =")[1].split("export type")[0])
recorder = """
const UI={colors:{background:2,accent:3}};
const boxes = [];
const port={width:32,height:32,fillColor(...box){ boxes.push(box); }};
const records = {};
for (const name of NAMES) { drawIcon(port,name,1); records[name]=boxes.splice(0); }
process.stdout.write(JSON.stringify(records));
"""
records = json.loads(subprocess.check_output(["node","-e",recipes+recorder.replace("NAMES",json.dumps(names))]))
drawer = []
for name, boxes in records.items():
    mask = Image.new("L",(32,32))
    for color,x,y,w,h in boxes:
        if isinstance(color,str):
            color = ["#ef6262","#42bde8","#42c878","#f0b44c"].index(color)+4
        mask.paste(color,(x,y,x+w,y+h))
    drawer.append('{"'+name+'", '+sprite(mask,0,0,32,32)+'}')
array("DrawerIcon","drawerIcons",drawer)

icons = image(EFFECTS, UI+"assets/images/emoticon.png")
offset = len(data)
for r,g,b,a in struct.iter_unpack("BBBB", icons.tobytes()):
    data.extend(struct.pack("<HB",rgb565((r<<16)|(g<<8)|b),a))
tables.append(f"constexpr unsigned iconOffset = {offset}, iconStride = {icons.width};\n")
meta = source(EFFECTS, UI+"components/effects/effect-sprites.ts").decode()
for name,x,y,w,h in re.findall(r"^  (\w+): \[(\d+), (\d+), (\d+), (\d+), 0x\w+\]", meta,re.M):
    tables.append(f"constexpr Icon icon_{name}{{{x},{y},{w},{h}}};\n")
meta = source(EFFECTS, UI+"components/effects/emoticon.ts").decode()
poses = []
for name,body in re.findall(r"const (\w+): PoseAnimation = \{(.*?)\n\}",meta,re.S):
    values = lambda key: [int(x) for x in re.findall(r"-?\d+", re.search(rf"{key}: [^\n]*?\.of\((.*?)\)",body)[1])] if re.search(rf"{key}: [^\n]*?\.of\(", body) else []
    seq = values("sequence") or [0]*int(re.search(r"new Uint8Array\((\d+)\)",body)[1])
    frames = re.findall(r"effectFrames\.(\w+)",body)
    xs, ys, alphas = values("offsetX"), values("offsetY"), values("opacity")
    def scalar(key, default=0):
        m = re.search(rf"\b{key}: (\d+)", body)
        return int(m[1]) if m else default
    w,h = scalar("width"),scalar("height")
    entries = []
    for i,idx in enumerate(seq):
        top = (h-40)//2+ys[i] if ys else 4
        entries.append(f'{{icon_{frames[idx]}, {xs[i] if xs else 0}, {top}, {alphas[i] if alphas else 255}}}')
    array("PoseStep","pose_"+name,entries)
    once = "true" if "once: true" in body else "false"
    poses.append(f'{{"{name}", {scalar("left")}, {scalar("top")}, {w}, {h}, {scalar("spread")}, {once}, pose_{name}, {len(entries)}}}')
array("IconPose","iconPoses",poses)
(ROOT/"sprites.bin").write_bytes(data)
(ROOT/"sprites.inc").write_text("// Generated by tools/import_sprites.py.\n"+"".join(tables), encoding="utf8", newline="\n")
