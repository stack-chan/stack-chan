"""Measure pairwise common volumes at a requested assembly pose without saving it."""

import argparse
import itertools
import tempfile
from pathlib import Path

from OCP.BRepAlgoAPI import BRepAlgoAPI_Common

from build import ROOT, cli, command
from geometry import bounds, check_step, require, volume, volumes


def at_pose(design, row, angles):
    commands = [command("config.activate", row=row)] if row else []
    for axis, value in angles.items():
        commands.append(command("joint.drive", joint=axis, value=value))
    with tempfile.TemporaryDirectory() as tmp:
        step = Path(tmp) / "pose.step"
        commands.extend([command("joint.list"), command("inspect.measure"),
                         command("file.export", path=str(step))])
        joints, report, _ = cli(design, commands=commands, results=True)[-3:]
        require(not any(joints[k] for k in ("conflicts", "errors", "floating")), "Unsolved pose")
        for joint in joints["joints"]:
            if joint["name"] in angles:
                value = joint["values"][0]["value"]
                require(abs(angles[joint["name"]] - value) < 1e-7,
                        f"{joint['name']} stopped at {value}°")
        volumes(report)
        return check_step(step, report)


def overlaps(solids):
    boxes = {name: bounds(shape) for name, shape in solids.items()}
    for a, b in itertools.combinations(solids, 2):
        box, other = boxes[a], boxes[b]
        if (box[:3] > other[3:]).any() or (other[:3] > box[3:]).any():
            continue
        op = BRepAlgoAPI_Common(solids[a], solids[b])
        require(op.IsDone(), f"Intersection failed for {a} and {b}")
        common = volume(op.Shape())
        if common > 1e-6:
            yield a, b, common


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("design", type=Path, help="Assembly path relative to case/solidcraft")
    parser.add_argument("--row", help="SolidCraft configuration name")
    parser.add_argument("--pan", type=float)
    parser.add_argument("--tilt", type=float)
    args = parser.parse_args()
    angles = {k: v for k, v in [("Pan", args.pan), ("Tilt", args.tilt)] if v is not None}
    solids = at_pose(ROOT / args.design, args.row, angles)
    pairs = list(overlaps(solids))
    for a, b, common in pairs:
        print(f"{a} / {b}    {common:.7f} mm³")
    print(f"{len(solids)} solids, {len(pairs)} overlapping pairs above 0.000001 mm³")


if __name__ == "__main__":
    main()
