"""Build or install an independent Stack-chan MOD package."""
import argparse
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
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
        subprocess.run([compiler, *linker, "--target=wasm32", "-mcpu=mvp", "-std=c++17", "-Oz", "-nostdlib",
                        "-ffreestanding", "-fno-builtin", "-fno-exceptions", "-fno-rtti",
                        "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event",
                        "-Wl,--export-memory,--max-memory=524288,--strip-all", "-I", ROOT / "sdk/include",
                        ROOT / "sdk/src/memory.cpp", *args.source, "-o", wasm], check=True)
        data = package(wasm.read_bytes(), 0)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)


def install(args):
    wasm, _ = unpack(args.package.read_bytes())
    sys.path.insert(0, str(Path(os.environ["IDF_PATH"]) / "components/partition_table"))
    import parttool

    target = parttool.ParttoolTarget(port=args.port)
    names = [parttool.PartitionName(name) for name in ("mod_a", "mod_b")]
    slots = [target.get_partition_info(name) for name in names]
    for index, slot in enumerate(slots):
        if (slot.type, slot.subtype, slot.size) != (1, 0x40 + index, SLOT_SIZE):
            raise ValueError(f"unexpected {slot.name} partition layout")

    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "partition.bin"
        def read(offset, length):
            subprocess.run([sys.executable, "-m", "esptool", "--port", args.port, "read_flash",
                            str(offset), str(length), str(path)], check=True)
            data = path.read_bytes()
            if len(data) != length:
                raise OSError("short MOD flash read")
            return data

        generations = []
        for slot in slots:
            prefix = read(slot.offset, SECTOR_SIZE)
            try:
                length, _, generation = header(prefix)
                if generation:
                    needed = HEADER.size + length - len(prefix)
                    if needed > 0:
                        sectors = (needed + SECTOR_SIZE - 1) // SECTOR_SIZE
                        prefix += read(slot.offset + SECTOR_SIZE, sectors * SECTOR_SIZE)
                    unpack(prefix)
            except ValueError:
                generation = 0
            generations.append(generation)
        next_generation = max(generations) + 1
        if next_generation > 0xffffffff:
            raise ValueError("MOD generation exhausted")
        index = generations.index(min(generations))
        contents = package(wasm, next_generation)
        path.write_bytes(contents)
        target.write_partition(names[index], str(path))
        sectors = (len(contents) + SECTOR_SIZE - 1) // SECTOR_SIZE
        if read(slots[index].offset, sectors * SECTOR_SIZE)[:len(contents)] != contents:
            raise ValueError("installed MOD did not match package on readback")
        print(f"Installed {slots[index].name}, generation {next_generation}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(required=True)
    compile_mod = actions.add_parser("build")
    compile_mod.add_argument("source", type=Path, nargs="+")
    compile_mod.add_argument("-o", "--output", required=True, type=Path)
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
