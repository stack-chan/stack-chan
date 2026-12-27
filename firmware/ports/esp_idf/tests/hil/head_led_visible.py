"""Check photographed LED colors and a stationary, non-emitting reference patch."""

import argparse
from pathlib import Path

from PIL import Image, ImageChops, ImageStat


def read_frame(path, box, reference):
    with Image.open(path) as source:
        for left, top, right, bottom in (box, reference):
            if not (0 <= left < right <= source.width and 0 <= top < bottom <= source.height):
                raise ValueError(f"{path}: ROI outside frame")
        rgb = source.convert("RGB")
        return rgb.size, ImageStat.Stat(rgb.crop(box)).median, rgb.crop(reference)


def has_landmark(patch):
    # Require edges in both directions so a flat background cannot verify framing.
    gray = patch.convert("L")
    w, h = gray.size
    if min(w, h) < 2:
        return False
    for dx, dy in ((1, 0), (0, 1)):
        first = gray.crop((0, 0, w - dx, h - dy))
        second = gray.crop((dx, dy, w, h))
        if ImageChops.difference(first, second).getextrema()[1] < 40:
            return False
    return True


def check(directory, box, reference):
    if max(box[0], reference[0]) < min(box[2], reference[2]) and max(box[1], reference[1]) < min(
        box[3], reference[3]
    ):
        raise ValueError("LED and reference regions overlap")
    size, dark, landmark = read_frame(directory / "baseline.png", box, reference)
    passed = max(dark) <= 45 and has_landmark(landmark)
    print(f"baseline RGB {dark}, reference edges and dark level: {'PASS' if passed else 'FAIL'}")
    for name in ("red", "green", "blue", "off"):
        frame_size, sample, patch = read_frame(directory / f"{name}.png", box, reference)
        if frame_size != size:
            raise ValueError(f"{name}: frame dimensions changed")
        drift = max(high for _, high in ImageChops.difference(landmark, patch).getextrema())
        delta = [int(value - ref) for value, ref in zip(sample, dark, strict=True)]
        if name == "off":
            match = max(sample) <= 45 and max(map(abs, delta)) <= 12
        else:
            channel = ("red", "green", "blue").index(name)
            other = max(value for i, value in enumerate(sample) if i != channel)
            match = delta[channel] >= 40 and sample[channel] - other >= 30
        match = match and drift <= 12
        print(
            f"{name}: RGB {sample}, delta {delta}, reference drift {drift}: "
            f"{'PASS' if match else 'FAIL'}"
        )
        passed &= match
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    for flag in ("--roi", "--reference"):
        parser.add_argument(
            flag, nargs=4, type=int, required=True, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM")
        )
    args = parser.parse_args()
    raise SystemExit(0 if check(args.directory, args.roi, args.reference) else 1)
