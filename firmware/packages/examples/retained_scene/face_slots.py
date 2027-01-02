"""Exercise the provisioning and install code without accessing a serial port."""
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch
import firmware
import mod


class MemoryDevice:
    port = "memory"

    def __init__(self):
        self.regions = {}

    def read(self, offset, length):
        return self.regions.get(offset, b"").ljust(length, b"\xff")[:length]

    def write_many(self, regions):
        self.regions.update(regions)

    def write(self, offset, data):
        self.regions[offset] = data

    def slots(self):
        return [table["mod_a"], table["mod_b"]]


layout = [("factory", 0, 0), ("mod_a", 1, 0x40), ("mod_b", 1, 0x41),
          ("voice_dict", 1, 0x42), ("phy_init", 1, 1), ("nvs", 1, 2)]
rows = b"".join(firmware.ROW.pack(0x50AA, kind, subtype, i * 0x100000, mod.SLOT_SIZE,
                                  name.encode(), 0)
                for i, (name, kind, subtype) in enumerate(layout, 1))
table = firmware.partitions(rows)


def bundle(archive, out):
    # Only the MOD is real. Do not retain a flashable test ZIP.
    with TemporaryDirectory(dir=out) as tmp:
        root = Path(tmp)
        for name in ["bootloader/bootloader.bin", "stack-chan-host.bin", "dict"]:
            path = root / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(bytes([0xe9]))
        (root / "partition_table").mkdir()
        (root / "partition_table/partition-table.bin").write_bytes(rows)
        args = SimpleNamespace(build_dir=root, dictionary=root / "dict",
                               default_mod=out / "standard-face.scmod", output=root / "test.zip")
        with patch.object(firmware, "release_notices", return_value=b"fixture"):
            firmware.package_release(args)
        images, parsed = firmware.load_release(args.output)
        assert parsed == table and images["default-behavior.scmod"] == archive
        return images


def provision(archive, out):
    initial = MemoryDevice()
    images = bundle(archive, out)
    firmware.flash_release(initial, images, table, True)
    ordinary = MemoryDevice()
    wasm, generation = mod.unpack(archive)
    assert generation == 0
    with patch.object(mod, "boot_selection", return_value=("mod_a", 1)):
        mod.install_on_device(ordinary, wasm)
    offset = table["mod_a"].offset
    assert initial.regions[offset] == ordinary.regions[offset]
    assert mod.unpack(initial.regions[offset]) == (wasm, 1)
    (out / "face-slot.scmod").write_bytes(ordinary.regions[offset])
    (out / "face-initial.scmod").write_bytes(initial.regions[offset])
