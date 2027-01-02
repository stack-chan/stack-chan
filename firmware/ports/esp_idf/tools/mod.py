"""Build or install an independent Stack-chan MOD package."""
import argparse
import os
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT.parents[1]
HEADER = struct.Struct("<4sIIII")
SLOT_SIZE = 512 * 1024
SECTOR_SIZE = 4096


def package(wasm, generation):
    if len(wasm) > SLOT_SIZE - HEADER.size or not wasm.startswith(b"\0asm\x01\0\0\0"):
        raise ValueError("expected a WebAssembly 1 module fitting a MOD partition")
    prefix = struct.pack("<4sIII", b"SCM1", len(wasm), zlib.crc32(wasm), generation)
    return prefix + struct.pack("<I", zlib.crc32(prefix)) + wasm


def header(data):
    if len(data) < HEADER.size:
        raise ValueError("truncated MOD package")
    magic, length, checksum, generation, header_checksum = HEADER.unpack_from(data)
    if (magic != b"SCM1" or not 8 <= length <= SLOT_SIZE - HEADER.size
            or header_checksum != zlib.crc32(data[:16])):
        raise ValueError("invalid MOD header")
    return length, checksum, generation


def unpack(data):
    length, checksum, generation = header(data)
    wasm = data[HEADER.size:HEADER.size + length]
    if (len(wasm) != length or checksum != zlib.crc32(wasm)
            or not wasm.startswith(b"\0asm\x01\0\0\0")):
        raise ValueError("invalid MOD package")
    return wasm, generation


def build(args):
    compiler = args.compiler
    if not compiler:
        emcc = shutil.which("em++")
        if emcc:
            compiler = Path(emcc).resolve().parents[1] / "bin" / ("clang++.exe" if os.name == "nt" else "clang++")
        else:
            compiler = "clang++"
    with tempfile.TemporaryDirectory() as tmp:
        wasm = Path(tmp) / "mod.wasm"
        linker = [f"-fuse-ld={args.linker}"] if args.linker else []
        subprocess.run(
            [
                compiler,
                *linker,
                "--target=wasm32",
                "-mcpu=mvp",
                f"-std={args.std}",
                "-O3" if getattr(args,"speed",False) else "-Oz",
                "-nostdlib",
                "-ffreestanding",
                "-fno-builtin",
                "-fno-exceptions",
                "-fno-rtti",
                "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event",
                "-Wl,--export-memory,--max-memory=524288,--strip-all",
                "-I",
                FIRMWARE / "core/include",
                "-I",
                FIRMWARE / "abi/include",
                "-I",
                FIRMWARE / "sdk/core/include",
                "-I",
                FIRMWARE / "sdk/providers/include",
                FIRMWARE / "sdk/src/memory.cpp",
                FIRMWARE / "core/conversation/turn.cpp",
                *args.source,
                "-o",
                wasm,
            ],
            check=True,
        )
        data = package(wasm.read_bytes(), 0)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)


def inspect_slot(read, offset):
    prefix = read(offset, SECTOR_SIZE)
    try:
        length, _, generation = header(prefix)
        if not generation:
            return 0
        needed = HEADER.size + length - len(prefix)
        if needed > 0:
            sectors = (needed + SECTOR_SIZE - 1) // SECTOR_SIZE
            prefix += read(offset + SECTOR_SIZE, sectors * SECTOR_SIZE)
        unpack(prefix)
        return generation
    except ValueError:
        return 0


def boot_selection(port, timeout=60, attempts=3):
    import re
    import time

    import serial
    from esptool.reset import HardReset

    def connect():
        stream = serial.Serial(port=None, baudrate=115200, timeout=0.25)
        stream.port = port
        stream.dtr = stream.rts = False
        stream.open()
        return stream

    last_error = None
    for _ in range(attempts):
        deadline = time.monotonic() + timeout
        tail = b""
        stream = None
        reset = False
        try:
            while time.monotonic() < deadline:
                try:
                    if stream is None:
                        stream = connect()
                        if not reset:
                            stream.reset_input_buffer()
                            HardReset(stream, uses_usb=True)()
                            reset = True
                    chunk = stream.read(stream.in_waiting or 1)
                except (serial.SerialException, OSError) as error:
                    last_error = error
                    if stream:
                        stream.close()
                        stream = None
                    time.sleep(0.1)
                    continue
                if not chunk:
                    continue
                lines = (tail + chunk).split(b"\n")
                tail = lines.pop()[-4096:]
                for line in lines:
                    ready = re.search(rb"mod-boot: ready slot=(mod_[ab]) generation=(\d+)", line)
                    if ready or b"mod-boot: recovery" in line:
                        return (ready[1].decode(), int(ready[2])) if ready else None
        finally:
            if stream is not None:
                stream.close()
    raise TimeoutError(
        f"No MOD boot result after {attempts} resets on {port}; no active slot confirmed."
    ) from last_error


def update_slot(generations, active):
    if active is not None:
        name, generation = active
        index = ("mod_a", "mod_b").index(name)
        if not generation or generations[index] != generation:
            raise ValueError("MOD slots changed after inspection")
        destination = 1 - index
    else:
        destination = generations.index(min(generations))
    generation = max(generations) + 1
    if generation > 0xFFFFFFFF:
        raise ValueError("MOD generation exhausted")
    return destination, generation


def install_on_device(device, wasm):
    slots = device.slots()

    def inspect():
        return [inspect_slot(device.read, slot.offset) for slot in slots]

    generations = inspect()
    active = boot_selection(device.port) if all(generations) else None
    index, generation = update_slot(generations, active)
    # Stop the SD installer before validating the snapshot and keep it stopped through the write.
    device.hold_in_rom = True
    if device.slots() != slots or inspect() != generations:
        raise ValueError("MOD slots changed. Reboot and retry installation.")
    device.write(slots[index].offset, package(wasm, generation))
    expected = slots[index].name, generation
    if boot_selection(device.port) != expected:
        raise RuntimeError("MOD written but the host did not select it on boot")
    print(f"Booted {slots[index].name}, generation {generation}.")
    return expected


def install(args):
    from firmware import Device, device_lock

    wasm, _ = unpack(args.package.read_bytes())
    with device_lock(args.port), Device(args.port) as device:
        install_on_device(device, wasm)


def export_sdk(args):
    core = FIRMWARE / "core/conversation"
    files = [core / "turn.h", core / "turn.cpp", ROOT / "tools/mod.py", ROOT / "tools/firmware.py"]
    files.extend((FIRMWARE / "core/include").rglob("*.hpp"))
    files.extend((FIRMWARE / "abi/include").rglob("*.h"))
    files.extend((FIRMWARE / "sdk/core/include").rglob("*.hpp"))
    files.extend((FIRMWARE / "sdk/providers/include").rglob("*.hpp"))
    files.append(FIRMWARE / "sdk/src/memory.cpp")
    files.extend(path for path in (FIRMWARE / "packages/standard_face").glob("*")
                 if path.is_file() and path.suffix in {".cpp", ".hpp"})
    files.extend(path for path in (FIRMWARE / "packages/examples").rglob("*")
                 if path.is_file() and (path.suffix in {".cpp", ".c", ".hpp", ".h", ".inc"}
                                        or path.name.startswith("LICENSE")))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        archive = Path(work) / "sdk.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as bundle:
            bundle.write(FIRMWARE.parent / "LICENSE", "LICENSE")
            bundle.write(FIRMWARE / "sdk/README.md", "README.md")
            for path in sorted(files):
                bundle.write(path, path.relative_to(FIRMWARE))
        archive.replace(args.output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(required=True)
    if (ROOT / "CMakeLists.txt").is_file():
        sdk = actions.add_parser(
            "export-sdk", help="Package the standalone MOD build and install tools"
        )
        sdk.add_argument("-o", "--output", required=True, type=Path)
        sdk.set_defaults(run=export_sdk)
    compile_mod = actions.add_parser("build")
    compile_mod.add_argument("source", type=Path, nargs="+")
    compile_mod.add_argument("-o", "--output", required=True, type=Path)
    compile_mod.add_argument(
        "--std",
        choices=("c++17", "c++20"),
        default="c++17",
        help="C++ standard; SceneBuilder requires C++20",
    )
    compile_mod.add_argument("--speed", action="store_true", help="Optimize for execution cost instead of package size")
    compile_mod.add_argument("--compiler", help="wasm32-capable clang++ with wasm-ld")
    compile_mod.add_argument("--linker", help="Explicit path to wasm-ld, if clang cannot locate it")
    compile_mod.set_defaults(run=build)
    swap = actions.add_parser("install")
    swap.add_argument("package", type=Path)
    swap.add_argument("--port", required=True)
    swap.set_defaults(run=install)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
