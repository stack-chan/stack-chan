"""Flash the factory and upgrade workflows into an in-memory device with independent boot selection."""

import argparse
import contextlib
import hashlib
import struct
import sys
import tempfile
import types
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent / "hil"))
import mod_update_cores3 as scenario
from mod_update_cores3 import firmware, mod


def layout():
    result = bytearray()
    for name, kind, subtype, offset, size in [
        ("nvs", 1, 2, 0x9000, 0x4000),
        ("phy_init", 1, 1, 0xF000, 4096),
        ("factory", 0, 0, 0x10000, 4 << 20),
        ("mod_a", 1, 0x40, 0x410000, 512 << 10),
        ("mod_b", 1, 0x41, 0x490000, 512 << 10),
        ("voice_dict", 1, 0x42, 0x510000, 2 << 20),
    ]:
        result.extend(firmware.ROW.pack(0x50AA, kind, subtype, offset, size, name.encode(), 0))
    result += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(result).digest()
    return bytes(result).ljust(4096, b"\xff")


def wifi_page():
    page = bytearray(b"\xff" * 4096)
    page[:4] = b"\xfe\xff\xff\xff"
    page[4:8] = bytes(4)
    page[32:34] = b"\xaa\xfe"
    for i, ns, key, value in [
        (0, 0, "wifi", b"\x07"),
        (1, 7, "ssid", b"testing\0"),
        (3, 7, "password", b"example\0"),
    ]:
        off = 64 + i * 32
        page[off : off + 4] = bytes([ns, 0x21 if ns else 1, 2 if ns else 1, 255])
        page[off + 8 : off + 24] = key.encode().ljust(16, b"\0")
        if ns:
            struct.pack_into("<H", page, off + 24, len(value))
            page[off + 32 : off + 32 + len(value)] = value
        else:
            page[off + 24] = value[0]
    return page


class MemoryDevice:
    port = "test"

    def __init__(self):
        self.memory = bytearray(b"\xff" * (8 << 20))
        self.written = []

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass

    def read(self, offset, length):
        return bytes(self.memory[offset : offset + length])

    def slots(self):
        table = firmware.partitions(self.read(firmware.TABLE, 4096))
        return [table["mod_a"], table["mod_b"]]

    def write(self, offset, data):
        self.memory[offset : offset + len(data)] = data
        self.written.append((offset, len(data)))

    def write_many(self, regions):
        for offset, data in regions:
            self.write(offset, data)

    def boot(self, port, rejected=None, recovery=None):
        choices = []
        failures = {}
        for p in self.slots():
            data = self.read(p.offset, p.size)
            try:
                wasm, generation = mod.unpack(data)
            except ValueError:
                failures[p.name] = "payload checksum"
                continue
            if generation:
                choices.append((generation, p.name, wasm))
        for generation, name, wasm in sorted(choices, reverse=True):
            if wasm.endswith(b"future"):
                failures[name] = "unsupported MOD ABI"
            elif wasm.endswith(b"bad"):
                if rejected is not None:
                    rejected.append((name, generation))
            else:
                return name, generation
        if recovery is not None:
            recovery.update(failures)
        return None


class UpdateTest(unittest.TestCase):
    def test_full_scenario(self):
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / "bootloader").mkdir()
            (work / "partition_table").mkdir()
            (work / "bootloader/bootloader.bin").write_bytes(b"\xe9boot")
            (work / "partition_table/partition-table.bin").write_bytes(layout())
            (work / "stack-chan-host.bin").write_bytes(b"\xe9first")
            dictionary = work / "dict"
            dictionary.write_bytes(b"realistic dictionary fixture")
            wasm = b"\0asm\1\0\0\0"
            files = []
            for variant in (b"default", b"user", b"bad", b"conversation", b"crc", b"future"):
                path = work / (variant.decode() + ".scmod")
                path.write_bytes(mod.package(wasm + variant, 0))
                files.append(path)
            release = work / "initial.zip"
            args = argparse.Namespace(
                build_dir=work, default_mod=files[0], dictionary=dictionary, output=release
            )
            licenses = work / "stackchan-licenses"
            licenses.mkdir()
            for component in ("BSL-1.0", "LovyanHAL", "M5Stack", "ShapoGFX"):
                (licenses / f"{component}.txt").write_text(f"{component} redistribution notice")
            bosch = licenses / "Bosch.txt"
            for missing in (True, False):
                if not missing:
                    bosch.write_bytes(b"  \n")
                with self.assertRaisesRegex(ValueError, "Bosch"):
                    firmware.package_release(args)
                self.assertFalse(release.exists())
            bosch.write_bytes(b"Bosch redistribution notice")
            firmware.package_release(args)
            with zipfile.ZipFile(release, "a") as archive:
                self.assertIn(bosch.read_bytes(), archive.comment)
                archive.comment = b""  # An older release still supports host updates.
            images, table = firmware.load_release(release)
            device = MemoryDevice()
            firmware.flash_release(device, images, table, True)
            # Retry of a setup interrupted between writing the default MOD and the dictionary.
            device.write(table["voice_dict"].offset, b"\xff" * table["voice_dict"].size)
            firmware.flash_release(device, images, table, True)
            device.write(table["nvs"].offset, wifi_page())
            newer = work / "newer.zip"
            notice = work / "esp-idf/stackchan_wakenet/assets/esp-sr-2.4.7-LICENSE.txt"
            notice.parent.mkdir(parents=True)
            notice.write_bytes(b"WakeNet redistribution notice")
            (work / "stack-chan-host.bin").write_bytes(b"\xe9second")
            args.output = newer
            firmware.package_release(args)
            with zipfile.ZipFile(newer) as archive:
                self.assertIn(notice.read_bytes(), archive.comment)
                for license_file in licenses.glob("*.txt"):
                    self.assertIn(license_file.read_bytes(), archive.comment)
            oversized = licenses / "extra.txt"
            oversized.write_bytes(b"x" * 65536)
            with self.assertRaises(ValueError):
                firmware.package_release(args)
            oversized.unlink()
            hardware = argparse.Namespace(
                release=release,
                update_release=newer,
                user_mod=files[1],
                fail_mod=files[2],
                conversation=files[3],
                crc_mod=files[4],
                abi_mod=files[5],
                port="test",
                backup_dir=work,
            )
            with (
                patch.object(firmware, "Device", return_value=device),
                patch.object(mod, "boot_selection", device.boot),
                patch.object(firmware, "device_lock", return_value=contextlib.nullcontext()),
            ):
                scenario.run(hardware)
            self.assertEqual(device.read(table["factory"].offset, 7), b"\xe9second")
            self.assertEqual(device.boot("test"), ("mod_a", 7))
            with self.assertRaisesRegex(ValueError, "already provisioned"):
                firmware.flash_release(device, images, table, True)

    def test_unknown_layout_and_existing_dictionary_preserved(self):
        images = dict(
            zip(
                firmware.FILES,
                (b"\xe9boot", layout(), b"\xe9host", b"dict", mod.package(b"\0asm\1\0\0\0", 0)),
                strict=True,
            )
        )
        table = firmware.checked(images)
        for target, data in (
            (0, b"foreign loader"),
            (0x8000, b"custom table"),
            (0x10000, b"different firmware"),
        ):
            device = MemoryDevice()
            device.write(target, data)
            device.written.clear()
            with self.assertRaises(ValueError):
                firmware.flash_release(device, images, table, True)
            self.assertFalse(device.written)
        device = MemoryDevice()
        device.write(firmware.TABLE, layout())
        device.write(table["voice_dict"].offset, b"existing dictionary")
        device.written.clear()
        with self.assertRaisesRegex(ValueError, "voice dictionary"):
            firmware.flash_release(device, images, table, True)
        self.assertFalse(device.written)
        firmware.flash_release(device, images, table, False)
        self.assertEqual(device.written, [(table["factory"].offset, 5)])
        self.assertEqual(device.read(table["voice_dict"].offset, 19), b"existing dictionary")

    def test_boot_report_reconnect_retry_and_fragmentation(self):
        resets = []
        chunks = []
        clock = iter(range(200))

        class Stream:
            in_waiting = 64

            def open(self):
                pass

            def close(self):
                pass

            def reset_input_buffer(self):
                pass

            def read(self, n):
                if not chunks:
                    return b""
                part = chunks.pop(0)
                if part is None:
                    raise OSError("USB disconnected")
                return part

        def reset(port, uses_usb):
            def action():
                resets.append(True)
                if len(resets) == 1:
                    chunks.extend([b"boot lost", None])
                else:
                    chunks.extend(
                        [
                            b"I mod-boot: rej",
                            b"ect slot=mod_a generation=3\n",
                            b"I mod-boot: ready slot=mod_b generation",
                            b"=2\r",
                            b"\n",
                        ]
                    )

            return action

        serial = types.SimpleNamespace(Serial=lambda **opts: Stream(), SerialException=OSError)
        modules = {"serial": serial, "esptool.reset": types.SimpleNamespace(HardReset=reset)}
        with (
            patch.dict(sys.modules, modules),
            patch("time.monotonic", side_effect=lambda: next(clock)),
            patch("time.sleep"),
        ):
            rejects = []
            selected = mod.boot_selection("test", timeout=12, rejected=rejects)
        self.assertEqual(selected, ("mod_b", 2))
        self.assertEqual(rejects, [("mod_a", 3)])
        self.assertEqual(len(resets), 2)
        chunks[:] = [
            b"\x1b[0;33mW mod-boot: recovery A=payload ",
            b"checksum B=unsupported MOD ABI\x1b[0m\r\n",
        ]
        with patch.dict(
            sys.modules,
            {
                **modules,
                "esptool.reset": types.SimpleNamespace(HardReset=lambda *a, **k: lambda: None),
            },
        ):
            reasons = {}
            self.assertIsNone(mod.boot_selection("test", timeout=1, recovery=reasons))
            self.assertEqual(reasons, {"mod_a": "payload checksum", "mod_b": "unsupported MOD ABI"})

    def test_unknown_or_mismatched_active_is_rejected(self):
        self.assertRaises(ValueError, mod.update_slot, [4, 3], ("mod_b", 2))
        self.assertEqual(mod.update_slot([4, 3], ("mod_b", 3)), (0, 5))


if __name__ == "__main__":
    unittest.main()
