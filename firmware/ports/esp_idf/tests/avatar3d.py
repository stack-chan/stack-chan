"""Run the CoreS3 band renderer and optionally save the 14 RGB565 scenes."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
expression = root / "components/expression"
gfx = Path(os.environ.get("STACKCHAN_SHAPOGFX_SOURCE", root / ".shapo-gfx"))
if (
    subprocess.check_output(["git", "-C", gfx, "rev-parse", "HEAD"], text=True).strip()
    != (root / "shapo-gfx.rev").read_text().strip()
):
    sys.exit("Run prepare.py to obtain the pinned ShapoGFX source.")

with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / "avatar3d.exe"
    asm = Path(work) / "assets.S"
    with asm.open("w") as stream:
        stream.write(".section .rdata\n" if os.name == "nt" else ".section .rodata\n")
        for name in ["sprites", "drawer_font", "task_indicator", "balloon", "face_masks"]:
            symbol = f"_binary_{name}_bin"
            stream.write(f".global {symbol}_start\n{symbol}_start:\n")
            stream.write(f'.incbin "{(expression / (name + ".bin")).as_posix()}"\n')
            stream.write(f".global {symbol}_end\n{symbol}_end:\n")
        if os.name != "nt":
            stream.write('.section .note.GNU-stack,"",@progbits\n')
    subprocess.run(
        [
            "g++",
            "-std=c++20",
            "-O2",
            "-I",
            expression / "include",
            "-I",
            root.parents[1] / "abi/include",
            "-I",
            gfx / "include",
            "-DSHAPOGFX_FORMAT_RGB565=1",
            "-DSHAPOGFX2D_LVGL_FONT=0",
            "-DSHAPOGFX2D_TEXT_EFFECT=0",
            "-DSHAPOGFX2D_TRANSFORM=0",
            "-DSHAPOGFX2D_ANTIALIAS=0",
            "-DSHAPOGFX2D_RIG=0",
            "-DSTACKCHAN_SHAPOGFX_UI=1",
            root / "main/avatar3d.cpp",
            root / "tests/avatar3d.cpp",
            asm,
            *(
                expression / f"{name}.cpp"
                for name in ["expression", "drawer_model", "localization", "mini_canvas"]
            ),
            *sorted((gfx / "src/gfx3d").glob("*.cpp")),
            *sorted((gfx / "src/gfx2d").glob("*.cpp")),
            "-o",
            exe,
        ],
        check=True,
    )
    subprocess.run([exe, *sys.argv[1:]], check=True)
