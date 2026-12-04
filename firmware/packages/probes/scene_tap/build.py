"""Compile the shared Scene C engine with WASI SDK's static math implementation."""

import argparse
import importlib.util
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW = HERE.parents[2]
MOD_TOOL = FW / "ports/esp_idf/tools/mod.py"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wasi-sdk", type=Path, required=True)
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    sdk = args.wasi_sdk.resolve()
    clang = sdk / "bin/clang"
    cpp = sdk / "bin/clang++"
    if not clang.is_file():
        clang = clang.with_suffix(".exe")
        cpp = cpp.with_suffix(".exe")
    sysroot = sdk / "share/wasi-sysroot"
    flags = [
        "--target=wasm32-wasi",
        f"--sysroot={sysroot}",
        "-mcpu=mvp",
        "-O2",
        "-ffreestanding",
        "-fno-builtin",
    ]
    scene = FW / "core/scene"
    with tempfile.TemporaryDirectory() as tmp:
        obj = Path(tmp) / "scene.o"
        subprocess.run([clang, *flags, "-std=c11", "-c", scene / "scene.c", "-o", obj], check=True)
        wasm = Path(tmp) / "mod.wasm"
        command = [
            cpp,
            *flags,
            "-std=c++17",
            "-nostdlib",
            "-fno-exceptions",
            "-fno-rtti",
            "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event",
            "-Wl,--export-memory,--max-memory=524288,--strip-all",
        ]
        for inc in (
            "core/include",
            "abi/include",
            "sdk/core/include",
            "sdk/providers/include",
            "core/scene",
        ):
            command += ["-I", FW / inc]
        command += [FW / "core/conversation/turn.cpp", HERE / "mod.cpp", obj, "-lc", "-o", wasm]
        subprocess.run(command, check=True)
        spec = importlib.util.spec_from_file_location("mod_tool", MOD_TOOL)
        mod_tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod_tool)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(mod_tool.package(wasm.read_bytes(), 0))


if __name__ == "__main__":
    main()
