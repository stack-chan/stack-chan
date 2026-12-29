"""Render the SDK on the device canvas and decode independently with ZXing."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import zxingcpp
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
IDF = ROOT / "ports/esp_idf"
EXPR = IDF / "components/expression"
LOADER = IDF / "components/mod_loader"
M3 = Path(os.environ.get("WASM3_SOURCE", IDF / ".wasm3/source")).resolve()
sys.path.insert(0, str(IDF / "tools"))
import mod


def main():
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        fonts = work / "fonts.s"
        fonts.write_text(".data\n" + "".join(
            f'.global _binary_{name}_bin_start\n_binary_{name}_bin_start:\n.incbin "{name}.bin"\n'
            for name in ("balloon", "drawer_font", "task_indicator")
        ))
        exe = work / "qr.exe"
        flags = ["-O2", "-Dd_m3UseDispatchLoop=1", "-Dd_m3HasGasMetering=1",
                 "-Dd_m3MaxLinearMemoryPages=8", "-Dd_m3MaxNativeStack=16384", "-I", M3]
        subprocess.run(["gcc", *flags, "-c", *sorted(p for p in M3.glob("m3_*.c")
                                                     if not p.name.startswith("m3_api_"))], cwd=work, check=True)
        subprocess.run([
            "g++", "-std=c++17", *flags, "-I", LOADER / "include", LOADER / "mod_loader.cpp",
            "-I", ROOT / "abi/include", "-I", EXPR / "include", Path(__file__).with_suffix(".cpp").resolve(),
            "drawer_model.cpp", "mini_canvas.cpp", "localization.cpp", fonts, *work.glob("*.o"), "-o", exe,
        ], cwd=EXPR, check=True)
        url = b"https://example.invalid/activate?state="
        tail = b"&user_code=ABCD-EFGH"
        payloads = [
            b"https://example.invalid/join",
            "https://example.invalid/登録?名=スタック".encode(),
            b"x" * 52, b"x" * 53, b"x" * 133, b"x" * 134,
            url + b"x" * (320 - len(url) - len(tail)) + tail,
        ]
        files = [work / f"{i}.pgm" for i in range(len(payloads))]
        (work / "payloads.hpp").write_text("constexpr stackchan::Text payloads[] = {\n" + "".join(
            '"' + "".join(f"\\x{b:02x}" for b in data) + '",\n' for data in payloads
        ) + "};\n")
        guest = work / "qr_guest.cpp"
        guest.write_bytes(Path(__file__).with_name(guest.name).read_bytes())
        package = work / "qr.scmod"
        subprocess.run([sys.executable, IDF / "tools/mod.py", "build", guest,
                        "-o", package, *sys.argv[1:]], check=True)
        wasm = work / "qr.wasm"
        wasm.write_bytes(mod.unpack(package.read_bytes())[0])
        subprocess.run([exe, wasm, *files], check=True)
        for path, data in zip(files, payloads):
            with Image.open(path.with_suffix(".pgm")) as image:
                codes = zxingcpp.read_barcodes(image)
                assert len(codes) == 1 and codes[0].bytes == data, len(data)
                scale = 4 if len(data) <= 52 else 3 if len(data) <= 133 else 2
                left, top, right, bottom = image.crop((72, 44, 248, 220)).point(lambda v: 255-v).getbbox()
                assert min(left, top, 176-right, 176-bottom) >= 4 * scale
                side = (right - left) // scale
                center = (side - 7) * scale + scale // 2
                for y in range(-2, 3):
                    for x in range(-2, 3):
                        pos = (72 + left + center + x * scale, 44 + top + center + y * scale)
                        assert image.getpixel(pos) == (255 if max(abs(x), abs(y)) == 1 else 0)
                assert image.crop((126, 224, 210, 240)).getbbox()
        print("QR screen decode, quiet zone, replacement and failure paths passed")


if __name__ == "__main__":
    main()
