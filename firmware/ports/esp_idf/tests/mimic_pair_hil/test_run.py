import contextlib
import hashlib
import importlib
import io
import os
import pathlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

import run
from transport import Rom

TOOLS = pathlib.Path(sys.argv.pop(1)).resolve()
sys.path.insert(0, str(TOOLS))
mod = importlib.import_module("mod")
firmware = importlib.import_module("firmware")


def sample():
    src = [
        "neck-hil: torque id=1 on=0 result=ack",
        "neck-hil: torque id=2 on=0 result=ack",
        "neck-hil: read t=0,1,2 raw=460,608",
        "mimic-hil: sent_txt=123456ab",
    ]
    rx = [
        "mimic-hil: origin=460,640",
        "mimic-hil: received_txt=123456ab",
        "mimic-hil: gate safe=1 pre=460,640 goal=464,642 limits=51,869,636,892",
    ]
    rx.extend(f"mimic-hil: sample={i} ok=1 raw=464,642" for i in range(10))
    rx.append("mimic-hil: released=1 result=1")
    rx.extend(
        [
            "mimic-hil: align phase=1 step=0 from=464,642 target=460,640 actual=460,640",
            "mimic-hil: resting=460,640",
        ]
    )
    return src, rx


class FixtureTest(unittest.TestCase):
    def test_stub_flow_control(self):
        class Stub:
            ESP_CMDS = {"READ_FLASH": 1}

            def __init__(self):
                self._port = self
                self.requests = []
                self.frames = []

            def check_command(self, _, code, request):
                offset, length, frame, window = struct.unpack("<IIII", request)
                self.requests.append((offset, length, frame, window))
                self.acked = 0
                self.frames = [
                    data[i : min(offset + length, i + frame)]
                    for i in range(offset, offset + length, frame)
                ]
                self.frames.append(hashlib.md5(data[offset : offset + length]).digest())

            def read(self):
                return self.frames.pop(0)

            def write(self, raw):
                ack = struct.unpack("<I", raw)[0]
                assert self.acked < ack <= self.acked + 1024
                self.acked = ack

        data = bytes(range(255)) * 222
        device = Rom("mock")
        stub = Stub()
        with (
            patch.object(device, "transfer", side_effect=lambda action: action(stub)),
            patch.object(device, "checksum", return_value=hashlib.md5(data).hexdigest()),
        ):
            self.assertEqual(device.read(0, len(data)), data)
        self.assertEqual(
            stub.requests,
            [(i, min(8192, len(data) - i), 1024, 1) for i in range(0, len(data), 8192)],
        )

    def test_encoder(self):
        a, b = sample()
        self.assertEqual(run.assess(a, b)["measured_displacement"], [4, 2])
        for frm, to in [
            ("goal=464", "goal=473"),
            ("raw=464,642", "raw=464,635"),
            ("result=1", "result=0"),
            ("received_txt=123456ab", "received_txt=88888888"),
            ("sample=5", "sample=9"),
        ]:
            with self.assertRaises(RuntimeError):
                run.assess(a, [line.replace(frm, to) for line in b])
        with self.assertRaises(RuntimeError):
            run.assess(a + ["neck-hil: torque id=1 on=1 result=ack"], b)

    def test_rollback_and_chip_binding(self):
        class Device:
            port = "fixture"

            def detach(self):
                pass

            def checksum(self, offset, size):
                return hashlib.md5(self.read(offset, size)).hexdigest()

            def read(self, offset, size):
                return self.regions[offset][:size]

            def write_many(self, regions):
                for address, data in regions:
                    self.regions[address][: len(data)] = data

        dev = Device()
        types = {
            "nvs": (1, 2),
            "mod_a": (1, 0x40),
            "mod_b": (1, 0x41),
            "voice_dict": (1, 0x42),
            "phy_init": (1, 1),
            "factory": (0, 0),
        }
        table = bytearray(b"\xff" * 4096)
        dev.regions = {firmware.TABLE: table}
        addr = 0x10000
        for index, name in enumerate(run.REGIONS):
            size = mod.SLOT_SIZE if name.startswith("mod_") else 4096
            firmware.ROW.pack_into(
                table, 32 * index, 0x50AA, *types[name], addr, size, name.encode(), 0
            )
            data = bytearray(b"\xff" * size)
            if name == "mod_a":
                blob = mod.package(b"\0asm\1\0\0\0", 11)
                data[: len(blob)] = blob
            dev.regions[addr] = data
            addr += size
        with (
            tempfile.TemporaryDirectory() as folder,
            patch.object(run, "identity", return_value="a"),
            contextlib.nullcontext()
            if os.name == "nt"
            else patch.object(run, "dpapi", side_effect=lambda b, _: bytes(b)[::-1]),
            patch.object(mod, "boot_selection", return_value=("mod_a", 11)),
        ):
            root = pathlib.Path(folder)
            guest = mod.package(b"\0asm\1\0\0\0", 0)
            (root / "conversation.scmod").write_bytes(guest)
            store = root / "backup"
            rec = run.snapshot(dev, store, table, root / "conversation.scmod", firmware, mod)
            before = {k: bytes(v) for k, v in dev.regions.items()}
            run.install(
                dev, rec, {"host.bin": b"\xe9host", "main.scmod": guest}, "main", firmware, mod
            )
            p = firmware.partitions(table)
            self.assertEqual(dev.read(p["nvs"].offset, p["nvs"].size), before[p["nvs"].offset])
            self.assertEqual(mod.unpack(dev.regions[p["mod_b"].offset])[1], 12)
            with patch.object(run, "identity", return_value="b"), self.assertRaises(ValueError):
                run.restore(dev, store, firmware, mod)
            with contextlib.redirect_stdout(io.StringIO()):
                run.restore(dev, store, firmware, mod)
            self.assertEqual(before, dev.regions)
            dev.regions[p["nvs"].offset][0] = 0
            with (
                contextlib.redirect_stdout(io.StringIO()),
                self.assertRaisesRegex(RuntimeError, "restored"),
            ):
                run.restore(dev, store, firmware, mod)
            self.assertEqual(before, dev.regions)


if __name__ == "__main__":
    unittest.main()
