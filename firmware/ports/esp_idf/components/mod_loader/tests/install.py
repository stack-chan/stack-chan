"""Exercise production installer and ESP-IDF parttool against a simulated serial flash."""
import os
from pathlib import Path
import sys
from types import SimpleNamespace
from unittest.mock import patch

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / "tools"))
sys.path.insert(0, str(Path(os.environ["IDF_PATH"]) / "components/partition_table"))
import mod
import parttool

def run(partition_table, hand, echo):
    # Replay ESP-IDF's partition lookup and erase/write sequence. Only
    # esptool's physical flash operations are substituted.
    table = Path(partition_table).read_bytes()
    flash = bytearray(b"\xff") * (16 * 1024 * 1024)
    flash[0x8000:0x8000 + len(table)] = table
    writes = []
    reads = []
    interrupted = False
    def serial(target, command, out=None):
        assert target.port == "SIM"
        op, offset, *params = command
        op = op.replace("-", "_")
        start = int(offset)
        if op == "read_flash":
            length, path = params
            reads.append((start, int(length)))
            Path(path).write_bytes(flash[start:start+int(length)])
        elif op == "erase_region":
            length = int(params[0])
            writes.append((start, length))
            flash[start:start+length] = b"\xff" * length
        elif op == "write_flash":
            data = Path(params[0]).read_bytes()
            length = len(data) // 2 if interrupted else len(data)
            writes.append((start, length))
            flash[start:start+length] = data[:length]
            if interrupted:
                raise RuntimeError("simulated disconnection")
        else:
            raise AssertionError(command)

    def call(args, check):
        assert check and args[1:6] == ["-m", "esptool", "--port", "SIM", "read_flash"]
        serial(SimpleNamespace(port="SIM"), args[5:])

    with patch.object(parttool.ParttoolTarget, "_call_esptool", serial), patch.object(mod.subprocess, "run", call):
        target = parttool.ParttoolTarget(port="SIM")
        slots = [target.get_partition_info(parttool.PartitionName(name)) for name in ("mod_a", "mod_b")]
        def slot(index):
            p = slots[index]
            return bytes(flash[p.offset:p.offset + p.size])
        def upload(path):
            mod.install(SimpleNamespace(port="SIM", package=Path(path)))
        # Existing bytes from an older firmware can lack a valid package header.
        legacy = b"SCM1" + b"\xff" * (mod.HEADER.size - 4)
        flash[slots[1].offset:slots[1].offset + len(legacy)] = legacy
        upload(hand)
        assert all(start % mod.SECTOR_SIZE == 0 and count % mod.SECTOR_SIZE == 0
                   for start, count in reads if start >= slots[0].offset)
        first = slot(0)
        assert mod.unpack(first) == (mod.unpack(Path(hand).read_bytes())[0], 1)
        interrupted = True
        try:
            upload(echo)
        except RuntimeError as err:
            assert str(err) == "simulated disconnection"
        else:
            raise AssertionError("write unexpectedly completed")
        assert slot(0) == first
        interrupted = False
        upload(echo)
        assert slot(0) == first
        assert mod.unpack(slot(1)) == (mod.unpack(Path(echo).read_bytes())[0], 2)
        second = slot(1)
        upload(hand)
        assert mod.unpack(slot(0))[1] == 3 and slot(1) == second
        assert all(any(p.offset <= start and start+length <= p.offset+p.size for p in slots)
                   for start, length in writes)
        max_size = max(Path(hand).stat().st_size, Path(echo).stat().st_size)
        assert all(length <= (max_size + mod.SECTOR_SIZE - 1) // mod.SECTOR_SIZE * mod.SECTOR_SIZE
                   for start, length in reads if start >= slots[0].offset)

if __name__ == "__main__":
    run(*sys.argv[1:])
