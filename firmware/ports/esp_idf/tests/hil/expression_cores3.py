"""Compare completed CoreS3 face frames with the desktop RGB565 renderer."""
import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

import serial
from esptool.reset import HardReset


ROOT = Path(__file__).resolve().parents[2]
EMOTIONS = "neutral angry sad happy sleepy doubtful cold hot".split()
HANDS = "rock-paper-scissors clap thinking".split()
PROPS = (
    "sing read-book play-guitar drink-mug play-bongos scratch-record type-keyboard "
    "pilot-joysticks turn-wheel take-photo whisk-bowl paint-brush water-plant use-magnifier"
).split()
EFFECTS = "heart angry sweat tear sleepy gloom thinking idea listening surprised blush shiver".split()


@contextmanager
def reference(compiler):
    source = ROOT / "components/expression"
    with tempfile.TemporaryDirectory() as tmp:
        asm = Path(tmp) / "sprites.S"
        executable = Path(tmp) / ("reference.exe" if os.name == "nt" else "reference")
        section = ".rdata" if os.name == "nt" else ".rodata"
        asm.write_text(f'.section {section}\n' + "".join(
            f'.global _binary_{name}_bin_start\n_binary_{name}_bin_start:\n.incbin "{(source/(name+".bin")).as_posix()}"\n'
            for name in ("sprites", "face_masks")))
        subprocess.run(
            [
                compiler,
                "-std=c++17",
                "-O2",
                "-ffp-contract=off",
                "-I",
                source / "include",
                source / "expression.cpp",
                source / "face_design.cpp",
                ROOT.parents[1] / "packages/probes/expression_gallery/reference.cpp",
                asm,
                "-o",
                executable,
            ],
            check=True,
        )
        with subprocess.Popen([executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
            try:
                yield proc
            finally:
                proc.stdin.close()


def receive(port, predicate, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        line = port.readline().decode(errors="replace").strip()
        if re.search(r"Guru Meditation|assert failed|MOD event .* failed|\[trap\]", line):
            raise RuntimeError(line)
        if predicate in line:
            return line
    raise TimeoutError(f"Missing {predicate}")


def prove(port, ref, expected):
    emotion, hand, prop, effect = expected
    deadline = time.monotonic() + 7
    visible = expired = False
    poses = set()
    samples = 0
    last = ""
    while time.monotonic() < deadline:
        port.write(b"proof 0 0\n")
        last = receive(port, "ui-proof:", 3)
        data = dict(re.findall(r"(\w+)=([^\s]+)", last))
        if (int(data["emotion"]), data["hand"], data["prop"], data["effect"]) != expected:
            continue
        inputs = [data[key] for key in (
            "emotion", "eyeL", "eyeR", "mouth", "breath", "hand", "handMs",
            "prop", "propMs", "effect", "effectMs")]
        inputs.extend(data.get(key, "0") for key in ("design", "lx", "ly", "rx", "ry"))
        ref.stdin.write(" ".join(inputs) + "\n")
        ref.stdin.flush()
        crc, pose, changed = ref.stdout.readline().split()
        if int(crc, 16) != int(data["crc"], 16):
            raise AssertionError(f"{last}\nExpected LCD region CRC {crc}")
        samples += 1
        visible |= changed == "1"
        poses.add(pose)
        if effect == "surprised" and int(data["effectMs"]) >= 576 and changed == "0":
            expired = True
        animated = any(key != "-" for key in (hand, prop, effect))
        if ((not animated or (visible and len(poses) >= 2)) and (effect != "surprised" or expired)):
            print(f"{EMOTIONS[emotion]} {hand} {prop} {effect}: {samples} matching LCD frame(s), "
                  f"{len(poses)} overlay state(s)", flush=True)
            return
    raise AssertionError(f"Did not observe requested display {expected}: {last}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    neutral = (0, "-", "-", "-")
    cases = [(i, "-", "-", "-") for i in range(len(EMOTIONS))]
    cases.extend((0, name, "-", "-") for name in HANDS)
    cases.extend((0, "-", name, "-") for name in PROPS)
    cases.extend((0, "-", "-", name) for name in EFFECTS)
    cases.extend([(3, "clap", "play-bongos", "heart"), neutral])
    with reference(args.compiler) as ref, serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)
        for i, expected in enumerate(cases):
            if i:
                port.write(b"tap 150 120\n")
            prove(port, ref, expected)
        print("All gallery selections rendered; final face is clear.", flush=True)


if __name__ == "__main__":
    main()
