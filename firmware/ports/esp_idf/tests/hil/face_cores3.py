"""Exercise the installed face-gallery MOD and verify LCD regions against desktop RGB565 frames."""
import argparse
import re
import time
import serial
from esptool.reset import HardReset
from expression_cores3 import receive, reference


def frame(port, oracle, design, emotion, gaze):
    deadline = time.monotonic() + 6
    observed = None
    while time.monotonic() < deadline:
        port.write(b"proof 0 0\n")
        line = receive(port, "ui-proof:", 3)
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line))
        observed = (fields["design"], fields["emotion"], fields["lx"], fields["rx"])
        if int(fields["design"]) != design or (emotion is not None and int(fields["emotion"]) != emotion):
            continue
        if gaze is not None and (float(fields["lx"]), float(fields["rx"])) != (gaze, -gaze):
            continue
        keys = ("emotion", "eyeL", "eyeR", "mouth", "breath", "hand", "handMs", "prop",
                "propMs", "effect", "effectMs", "design", "lx", "ly", "rx", "ry")
        oracle.stdin.write(" ".join(fields[k] for k in keys) + "\n")
        oracle.stdin.flush()
        expected, _, _ = oracle.stdout.readline().split()
        if int(fields["crc"], 16) != int(expected, 16):
            raise AssertionError(f"{line}\nExpected {expected}")
        return fields
    raise TimeoutError(f"Face {design}, emotion {emotion}, gaze {gaze}; last design/emotion/gaze {observed}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--compiler", default="g++")
    args = cli.parse_args()
    cases = [(i, 0, 0) for i in range(8)] + [(7, 3, 0), (7, 2, 0), (7, 1, 0), (3, 0, 0), (3, 0, .5)]
    with reference(args.compiler) as oracle, serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)
        hashes = []
        for index, case in enumerate(cases):
            if index:
                port.write(b"tap 150 120\n")
            data = frame(port, oracle, *case)
            hashes.append(data["crc"])
            print(f"design={case[0]} emotion={case[1]} gaze={case[2]} LCD CRC {data['crc']}", flush=True)
        assert len(set(hashes[:11])) == 11
        assert hashes[11] == hashes[3] and hashes[12] != hashes[11]
        port.write(b"tap 150 120\n")
        offsets, gaze_values, motion_hashes = set(), set(), set()
        deadline = time.monotonic() + 9
        while time.monotonic() < deadline:
            data = frame(port, oracle, 0, 0, None)
            gaze_values.add((data["lx"], data["ly"]))
            offsets.add(data["breath"])
            motion_hashes.add(data["crc"])
            if len(gaze_values) >= 3 and len(offsets) >= 3 and len(motion_hashes) >= 3:
                break
        assert min(map(len, (offsets, gaze_values, motion_hashes))) >= 3
        port.write(b"tap 150 120\n")
        assert frame(port, oracle, 0, 0, 0)["crc"] == hashes[0]
        print(f"Eight faces, four avatar expressions, per-eye gaze and {len(gaze_values)} saccade states matched; initial face restored.")


if __name__ == "__main__":
    main()
