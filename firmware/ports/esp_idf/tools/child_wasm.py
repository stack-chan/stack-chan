"""Normalize a compiler-produced scalar child Wasm artifact (not a validator)."""
import argparse
from pathlib import Path

HEADER = bytes.fromhex("0061736d01000000")
EMPTY_LLVM_TABLE = bytes.fromhex("0170010101")


def read_uleb(raw: bytes, pos: int) -> tuple[int, int]:
    value = 0
    for shift in range(0, 35, 7):
        if pos >= len(raw):
            break
        byte = raw[pos]
        pos += 1
        if shift == 28 and byte & 0xF0:
            break
        value |= (byte & 127) << shift
        if not byte & 128:
            return value, pos
    raise ValueError("invalid section length")


def normalize(raw: bytes) -> bytes:
    if not raw.startswith(HEADER):
        raise ValueError("not Wasm v1")
    result = bytearray(HEADER)
    pos = len(HEADER)
    removed_table = False
    while pos < len(raw):
        start = pos
        section = raw[pos]
        length, pos = read_uleb(raw, pos + 1)
        end = pos + length
        if end > len(raw):
            raise ValueError("truncated section")
        if section == 4:
            if removed_table or raw[pos:end] != EMPTY_LLVM_TABLE:
                raise ValueError("child artifact contains a non-empty or non-fixed table")
            removed_table = True
        elif section == 9:
            raise ValueError("child artifact contains an element section")
        else:
            result.extend(raw[start:end])
        pos = end
    # The actual child admission and Wasm3 loader still reject invalid instructions,
    # exports, imports, types and other unsupported metadata.
    return bytes(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(normalize(args.source.read_bytes()))


if __name__ == "__main__":
    main()
