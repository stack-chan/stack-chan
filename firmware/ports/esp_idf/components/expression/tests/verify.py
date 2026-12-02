"""Build the CPU renderer and compare a complete animation frame with the original PNG layers."""
from array import array
from io import BytesIO
from pathlib import Path
import subprocess
import tempfile
import gzip
from PIL import Image

root = Path(__file__).resolve().parents[1]
repo = next((p for p in root.parents if (p / ".git").exists()), root.parents[4])
revision = "c8fc50f1f53cf8df222bc977b4f468d64071687c"


def asset(path):
    local = repo / path.replace("firmware/", "firmware/ports/moddable/", 1)
    if local.is_file():
        return local.read_bytes()
    return subprocess.check_output(["git", "show", f"{revision}:{path}"], cwd=repo)


with tempfile.TemporaryDirectory() as temporary:
    directory = Path(temporary)
    # IDF EMBED_FILES supplies this symbol on-device.
    asm = directory / "atlas.S"
    asm.write_text('.section .rodata\n.global _binary_sprites_bin_start\n_binary_sprites_bin_start:\n'
                   f'.incbin "{(root/"sprites.bin").as_posix()}"\n')
    with asm.open("a") as f:
        f.write('.global _binary_task_indicator_bin_start\n_binary_task_indicator_bin_start:\n'
                f'.incbin "{(root/"task_indicator.bin").as_posix()}"\n')
        f.write(
            ".global _binary_balloon_bin_start\n_binary_balloon_bin_start:\n"
            f'.incbin "{(root / "balloon.bin").as_posix()}"\n'
        )
        f.write('.global _binary_drawer_font_bin_start\n_binary_drawer_font_bin_start:\n'
                f'.incbin "{(root/"drawer_font.bin").as_posix()}"\n'
                '.global _binary_drawer_font_bin_end\n_binary_drawer_font_bin_end:\n')
    with asm.open("a") as f:
        f.write(
            ".global _binary_face_masks_bin_start\n_binary_face_masks_bin_start:\n"
            f'.incbin "{(root / "face_masks.bin").as_posix()}"\n'
            '.section .note.GNU-stack,"",@progbits\n'
        )
    abi = repo / "firmware/abi/include"
    faces = directory / "faces.exe"
    subprocess.run(
        [
            "g++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            root / "include",
            "-I",
            abi,
            root / "expression.cpp",
            root / "face_design.cpp",
            root / "tests/faces.cpp",
            asm,
            "-o",
            faces,
        ],
        check=True,
    )
    avatar = directory / "avatar.rgb565"
    subprocess.run([faces, avatar], check=True)
    expected = array("H", [0]) * (320*240)
    parts = [("head-normal", 60,60,200,120,0,0xffd97e), ("hand-left-happy",52,140,42,36,0,0xff8a2a),
             ("hand-right-happy",226,140,42,36,0,0xff8a2a), ("eye-left-happy",104,96,28,28,0,0x24384c),
             ("eye-left-happy",188,96,28,28,3,0x24384c), ("mouth-normal",120,130,80,32,3,0xdc506e)]
    for name,x,y,w,h,variant,rgb in parts:
        path = "firmware/host/modules/ui/assets/images/faces/image-avatar/stackchan-demo/stackchan-demo-"+name+".png"
        png = Image.open(BytesIO(asset(path)))
        alpha = png.convert("RGBA").getchannel("A").crop((variant*w,0,(variant+1)*w,h))
        for j in range(h):
            for i in range(w):
                a = alpha.getpixel((i,j))
                index = (y+j)*320+x+i
                old = expected[index]
                values = [(old>>11, rgb>>19), ((old>>5)&63, (rgb>>10)&63), (old&31,(rgb>>3)&31)]
                r,g,b = ((src*a+dst*(255-a)+127)//255 for dst,src in values)
                expected[index] = (r<<11) | (g<<5) | b
    if expected.tobytes() != avatar.read_bytes():
        raise AssertionError("Stackchan demo avatar differs from the authored happy pack")
    drawer = directory / "drawer.exe"
    subprocess.run(
        [
            "g++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            root / "include",
            "-I",
            abi,
            root / "expression.cpp",
            root / "drawer_model.cpp",
            root / "localization.cpp",
            root / "mini_canvas.cpp",
            root / "tests/drawer.cpp",
            asm,
            "-o",
            drawer,
        ],
        check=True,
    )
    subprocess.run([drawer], check=True)
    exe = directory / "render.exe"
    subprocess.run(
        [
            "g++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            root / "include",
            "-I",
            abi,
            root / "expression.cpp",
            root / "tests/render.cpp",
            asm,
            "-o",
            exe,
        ],
        check=True,
    )
    subprocess.run([exe],check=True)
    actual = directory / "bongos.rgb565"
    subprocess.run([exe, actual],check=True)
    expected = array("H", [0])*(320*240)
    layers = [("color-outline", 0x8b4548), ("color-fill", 0xcb764b), ("color-accent",0xffda8b),
              ("outer-mask", 0xffffff), ("inner-mask",0)]
    for layer, rgb in layers:
        path = f"firmware/mods/examples/hand_props/assets/hand-props-{layer}.png"
        image = Image.open(BytesIO(asset(path)))
        mask = image.convert("RGBA").getchannel("A").crop((273,261,403,331))
        color = ((rgb>>8)&0xf800) | ((rgb>>5)&0x7e0) | ((rgb>>3)&0x1f)
        for y in range(70):
            for x in range(130):
                if mask.getpixel((x,y)):
                    expected[(163+y)*320+93+x]=color
    if actual.read_bytes() != expected.tobytes():
        raise AssertionError("play-bongos frame differs from authored layers at 160 ms")
    subprocess.run([exe, actual, "icons"],check=True)
    path = "firmware/host/modules/ui/components/foundation/__tests__/ui-controls/icons.rgba.gz"
    golden = gzip.decompress(asset(path))
    # The original Piu simulator recorded BGRA after expanding the RGB565 channels.
    expected = array("H", (((r>>3)<<11)|((g>>2)<<5)|(b>>3)
                            for b,g,r,a in zip(golden[::4],golden[1::4],golden[2::4],golden[3::4])))
    if actual.read_bytes() != expected.tobytes():
        raise AssertionError("Drawer icons differ from original enabled/disabled framebuffer")
print("Face, gestures, strip composition, authored bongo frame and drawer golden passed")
