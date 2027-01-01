"""Package a CoreS3 release, provision a new device, or update its host application."""

import argparse
import contextlib
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
from dataclasses import dataclass
from itertools import pairwise
from pathlib import Path

import mod

TABLE = 0x8000
SECTOR = mod.SECTOR_SIZE
FILES = (
    "bootloader.bin",
    "partition-table.bin",
    "stack-chan-host.bin",
    "stackchan-ja.aqd",
    "default-behavior.scmod",
)
ROW = struct.Struct("<HBBII16sI")


@dataclass(frozen=True)
class Partition:
    name: str
    type: int
    subtype: int
    offset: int
    size: int


def partitions(data):
    entries = {}
    ordered = []
    for pos in range(0, min(len(data), 0xC00), ROW.size):
        magic, kind, subtype, offset, length, label, flags = ROW.unpack_from(data, pos)
        if magic == 0xFFFF:
            break
        if magic == 0xEBEB:
            if data[pos + 16 : pos + 32] != hashlib.md5(data[:pos]).digest():
                raise ValueError("invalid partition table checksum")
            break
        if magic != 0x50AA or not length or offset % SECTOR or length % SECTOR:
            raise ValueError("invalid partition table")
        name = label.partition(b"\0")[0].decode("ascii")
        if (
            name in entries
            or flags
            or offset < TABLE + SECTOR
            or offset + length > 16 * 1024 * 1024
        ):
            raise ValueError("unexpected partition entry")
        part = Partition(name, kind, subtype, offset, length)
        entries[name] = part
        ordered.append(part)
    ordered.sort(key=lambda part: part.offset)
    if any(a.offset + a.size > b.offset for a, b in pairwise(ordered)):
        raise ValueError("overlapping partitions")
    for name, kind, subtype, length in (
        ("mod_a", 1, 0x40, mod.SLOT_SIZE),
        ("mod_b", 1, 0x41, mod.SLOT_SIZE),
        ("nvs", 1, 2, None),
        ("factory", 0, 0, None),
        ("phy_init", 1, 1, None),
        ("voice_dict", 1, 0x42, None),
    ):
        p = entries.get(name)
        if not p or (p.type, p.subtype) != (kind, subtype) or (length and p.size != length):
            raise ValueError(f"unexpected {name} partition")
    return entries


@contextlib.contextmanager
def device_lock(port):
    """Serialize the separate ROM read, boot inspection, and ROM write operations on this PC."""
    import os

    port_id = port.upper().split("\\")[-1] if os.name == "nt" else os.path.realpath(port)
    token = hashlib.sha256(port_id.encode()).hexdigest()[:24]
    path = Path(tempfile.gettempdir()) / ("stackchan-port-" + token + ".lock")
    with path.open("a+b") as lock:
        if os.name == "nt":
            import msvcrt

            if not lock.seek(0, 2):
                lock.write(b"0")
                lock.flush()
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl

            fcntl.flock(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


class Device:
    hold_in_rom = False

    def __init__(self, port):
        self.port = port
        self.temp = None

    def __enter__(self):
        self.temp = tempfile.TemporaryDirectory()
        return self

    def __exit__(self, *args):
        self.temp.cleanup()

    def command(self, *args):
        for attempt in range(5):
            baud = "921600" if attempt < 2 else "460800"
            command = [
                sys.executable,
                "-m",
                "esptool",
                "--chip",
                "esp32s3",
                "--port",
                self.port,
                "--baud",
                baud,
                "--after",
                "no-reset" if self.hold_in_rom else "hard-reset",
                *args,
            ]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if result.returncode == 0:
                return
            output = result.stdout.decode(errors="replace")
            transient = any(
                message in output.lower()
                for message in (
                    "could not open",
                    "cannot configure port",
                    "serial exception",
                    "failed to connect",
                    "no serial data received",
                    "readfile",
                    "writefile",
                    "packet content transfer stopped",
                    "timed out waiting for packet",
                )
            )
            if not transient or attempt == 4:
                print(output, file=sys.stderr)
                result.check_returncode()
            time.sleep(1 + attempt)

    def read(self, offset, length):
        if length > 512 * 1024:
            block = 512 * 1024
            return b"".join(
                self.read(offset + start, min(block, length - start))
                for start in range(0, length, block)
            )
        path = Path(self.temp.name) / "read.bin"
        self.command("read-flash", hex(offset), hex(length), str(path))
        data = path.read_bytes()
        if len(data) != length:
            raise OSError("incomplete flash read")
        return data

    def slots(self):
        table = partitions(self.read(TABLE, SECTOR))
        return [table[name] for name in ("mod_a", "mod_b")]

    def write_many(self, regions):
        args = []
        for offset, data in regions:
            path = Path(self.temp.name) / f"{offset:x}.bin"
            path.write_bytes(data)
            args.extend([hex(offset), str(path)])
        self.command("write-flash", *args)
        self.hold_in_rom = False
        self.command("verify-flash", *args)

    def write(self, offset, data):
        self.write_many([(offset, data)])


def checked(images):
    table = partitions(images["partition-table.bin"])
    if len(images["bootloader.bin"]) > TABLE or len(images["partition-table.bin"]) > SECTOR:
        raise ValueError("bootloader or partition table exceeds its region")
    for file, name in (("stack-chan-host.bin", "factory"), ("stackchan-ja.aqd", "voice_dict")):
        if not 0 < len(images[file]) <= table[name].size:
            raise ValueError(f"invalid {file} size")
    for file in ("bootloader.bin", "stack-chan-host.bin"):
        if images[file][:1] != b"\xe9":
            raise ValueError(f"invalid ESP image {file}")
    wasm, generation = mod.unpack(images["default-behavior.scmod"])
    if generation or len(images["default-behavior.scmod"]) != mod.HEADER.size + len(wasm):
        raise ValueError("expected a distribution MOD package with generation zero")
    return table


def release_notices(source):
    licenses = source / "stackchan-licenses"
    notices = {path.stem: path.read_bytes() for path in sorted(licenses.glob("*.txt"))}
    for component in ("BSL-1.0", "Bosch", "LovyanHAL", "M5Stack", "ShapoGFX"):
        if not notices.get(component, b"").strip():
            raise ValueError(f"missing or empty release notice for {component} in {licenses}")
    wakenet = source / "esp-idf/stackchan_wakenet/assets/esp-sr-2.4.7-LICENSE.txt"
    if wakenet.is_file():
        notices["WakeNet"] = wakenet.read_bytes()
    comment = b"\n\n".join(notices.values())
    if len(comment) > 65535:
        raise ValueError("release notices exceed the ZIP comment limit")
    return comment


def package_release(args):
    source = args.build_dir
    if (source / "stackchan-local-tts-notices").exists():
        raise ValueError("Model-enabled TTS firmware is a developer build; the public release format cannot yet carry its full license notices")
    paths = (
        source / "bootloader/bootloader.bin",
        source / "partition_table/partition-table.bin",
        source / "stack-chan-host.bin",
        args.dictionary,
        args.default_mod,
    )
    images = {name: path.read_bytes() for name, path in zip(FILES, paths, strict=True)}
    checked(images)
    hashes = {name: hashlib.sha256(data).hexdigest() for name, data in images.items()}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        tmp = Path(work) / "release.zip"
        with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_DEFLATED) as bundle:
            bundle.comment = release_notices(source)
            for name, data in images.items():
                bundle.writestr(name, data)
            bundle.writestr("manifest.json", json.dumps({"format": 1, "sha256": hashes}, indent=2))
        tmp.replace(args.output)
    print(f"Packaged {args.output}")


def load_release(path):
    with zipfile.ZipFile(path) as bundle:
        if sorted(bundle.namelist()) != sorted((*FILES, "manifest.json")):
            raise ValueError("unexpected release contents")
        manifest = json.loads(bundle.read("manifest.json"))
        images = {name: bundle.read(name) for name in FILES}
    if manifest.get("format") != 1 or manifest.get("sha256") != {
        name: hashlib.sha256(data).hexdigest() for name, data in images.items()
    }:
        raise ValueError("release checksum mismatch")
    return images, checked(images)


def flash_release(device, images, table, initial):
    current = device.read(TABLE, SECTOR)
    blank = all(x == 0xFF for x in current)
    if not blank and partitions(current) != table:
        raise ValueError("device and release partition layouts differ")
    if not initial:
        if blank:
            raise ValueError("empty device requires setup")
        device.write(table["factory"].offset, images["stack-chan-host.bin"])
        return
    wasm, _ = mod.unpack(images["default-behavior.scmod"])
    initial_mod = mod.package(wasm, 1)
    for name in ("mod_a", "mod_b"):
        prefix = device.read(table[name].offset, SECTOR)
        if prefix[: mod.HEADER.size] == b"\xff" * mod.HEADER.size:
            continue
        retry = name == "mod_a" and device.read(table[name].offset, len(initial_mod)) == initial_mod
        if not retry:
            raise ValueError("MOD slots already provisioned; use update or mod.py install")
    regions = [
        (0, images["bootloader.bin"]),
        (TABLE, images["partition-table.bin"]),
        (table["factory"].offset, images["stack-chan-host.bin"]),
        (table["mod_a"].offset, initial_mod),
    ]
    dictionary = images["stackchan-ja.aqd"]
    part = table["voice_dict"]
    stored = device.read(part.offset, part.size)
    if not stored.startswith(dictionary):
        # Resume only a matching prefix followed entirely by erased flash.
        prefix = stored.rstrip(b"\xff")
        if prefix and (blank or len(prefix) < SECTOR or not dictionary.startswith(prefix)):
            raise ValueError(
                "existing voice dictionary differs from the release; setup will preserve it"
            )
        regions.append((part.offset, dictionary))
    if blank:
        # A custom firmware can keep its partition table elsewhere. An erased
        # sector at 0x8000 alone does not establish that these ranges are free.
        for offset, data in regions:
            sectors = (len(data) + SECTOR - 1) // SECTOR
            before = device.read(offset, sectors * SECTOR)
            expected = data.ljust(len(before), b"\xff")
            if before != b"\xff" * len(before) and before != expected:
                raise ValueError(
                    f"unknown data at {offset:#x} on device without the expected partition table"
                )
    device.write_many(regions)


def deploy(args):
    images, table = load_release(args.release)
    with device_lock(args.port), Device(args.port) as device:
        flash_release(device, images, table, args.action == "setup")
    print("Initial setup completed." if args.action == "setup" else "Updated host application.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    if (mod.ROOT / "CMakeLists.txt").is_file():
        pack = commands.add_parser("package")
        pack.add_argument("--build-dir", type=Path, default=mod.ROOT / "build")
        pack.add_argument("--default-mod", type=Path, required=True)
        pack.add_argument(
            "--dictionary",
            type=Path,
            default=mod.FIRMWARE / "vendor/stackchan-voice/data/stackchan-ja.aqd",
        )
        pack.add_argument("-o", "--output", type=Path, required=True)
        pack.set_defaults(run=package_release)
    for name in ("setup", "update"):
        cmd = commands.add_parser(name)
        cmd.add_argument("release", type=Path)
        cmd.add_argument("--port", required=True)
        cmd.set_defaults(run=deploy)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
