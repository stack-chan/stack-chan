"""Compare one visible head LED against a photographed off baseline."""
import argparse
from pathlib import Path

from PIL import Image, ImageStat


def levels(path, box):
    with Image.open(path) as source:
        x, y, right, bottom = box
        if not (0 <= x < right <= source.width and 0 <= y < bottom <= source.height):
            raise ValueError(f"{path}: ROI outside frame")
        return source.size, ImageStat.Stat(source.convert("RGB").crop(box)).median


def check(directory, box):
    size, dark = levels(directory / "baseline.png", box)
    passed = True
    for name in ("red", "green", "blue", "off"):
        frame_size, sample = levels(directory / f"{name}.png", box)
        if frame_size != size:
            raise ValueError(f"{name}: frame dimensions changed")
        delta = [int(value - ref) for value, ref in zip(sample, dark)]
        if name == "off":
            match = max(map(abs, delta)) <= 12
        else:
            channel = ("red", "green", "blue").index(name)
            other = max(value for i, value in enumerate(delta) if i != channel)
            match = delta[channel] >= 40 and delta[channel] - other >= 30
        print(f"{name}: RGB delta {delta} {'PASS' if match else 'FAIL'}")
        passed &= match
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--roi", nargs=4, type=int, required=True,
                        metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"))
    args = parser.parse_args()
    raise SystemExit(0 if check(args.directory, args.roi) else 1)
