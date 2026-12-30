"""Exercise the release checks on disposable files, using the real CLI."""

import shutil
import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

import build
from geometry import check_step, check_stl, require, volumes


def public_steps(case):
    graph = build.dependencies(build.ROOT, build.PUBLIC)
    expected = {path.with_suffix(".step") for key, links in graph.items()
                if not links and key.parts[0] != "avatar2" for path, _ in build.variants(key)}
    actual = {p.relative_to(case) for p in case.glob("*/*.step")
              if p.parent.name in ("v1", "backpack") or p.parent.name.startswith("case_")}
    require(expected == actual and len(expected) == 21,
            f"Expected 21 public STEP files. Missing: {expected - actual}, unexpected: {actual - expected}")
    return sorted(expected)


class CaseBuild(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name).resolve()

    def test_design_inventory(self):
        graph = build.dependencies(build.ROOT, build.PUBLIC)
        self.assertEqual(len(public_steps(build.ROOT.parent)), 21)
        for case in build.CASES:
            self.assertEqual(len(graph[Path(case + ".sc")]), 5, case)
        for assembly, count in {
            "avatar2/mechanism.sc": 3,
            "v1/case.sc": 7, "v1/feet.sc": 2,
            "case_RS30X/case.sc": 3, "case_SG90/case.sc": 3, "case_SCS0009/case.sc": 3,
        }.items():
            self.assertEqual(len(graph[Path(assembly)]), count, assembly)

    def test_missing_reference_step(self):
        with self.assertRaisesRegex(ValueError, "Missing"):
            public_steps(self.folder)
        for path in public_steps(build.ROOT.parent):
            if path.name != "gear_XL330_narrow.step":
                (self.folder / path.parent).mkdir(exist_ok=True)
                (self.folder / path).touch()
        with self.assertRaisesRegex(ValueError, "gear_XL330_narrow"):
            public_steps(self.folder)

    def test_missing_link(self):
        shutil.copyfile(build.ROOT / "v1/feet.sc", self.folder / "feet.sc")
        with self.assertRaisesRegex(ValueError, "Broken link"):
            build.dependencies(self.folder, [Path("feet.sc")])

    def test_unlinked_copy_is_private(self):
        item = build.ROOT / "backpack/backpack_400mah.sc"
        shutil.copyfile(item, self.folder / "pack.sc")
        shutil.copyfile(item, self.folder / "prototype.sc")
        self.assertEqual(list(build.dependencies(self.folder, [Path("pack.sc")])), [Path("pack.sc")])

    def test_nested_edit(self):
        for part in (build.ROOT / "v1").glob("*.sc"):
            shutil.copyfile(part, self.folder / part.name)
        bottom = self.folder / "feet_bottom.sc"
        parent = self.folder / "feet.sc"
        top = self.folder / "case.sc"
        before = sum(volumes(build.cli(top)))
        edited = self.folder / "edit.sc"
        nominal = build.cli(bottom)
        thickness = next(p["value"] for p in nominal["params"] if p["name"] == "floor_thickness")
        build.cli(bottom, "--param", f"floor_thickness={thickness + 0.2} mm", "--save", edited,
                  commands=[build.command("parameters.list")])
        updated = build.validate(edited, True)
        change = sum(volumes(updated)) - sum(volumes(nominal))
        self.assertGreater(change, 0)
        self.assertEqual(updated["bodies"][0]["bbox"], nominal["bodies"][0]["bbox"])
        edited.replace(bottom)
        with self.assertRaisesRegex(ValueError, "Stale"):
            build.check_links(parent, False)
        build.check_links(parent, True)
        with self.assertRaisesRegex(ValueError, "Stale"):
            build.check_links(top, False)
        build.check_links(top, True)
        self.assertAlmostEqual(sum(volumes(build.cli(top))) - before, change, places=4)

    def test_avatar_motion(self):
        model = build.ROOT / "avatar2/mechanism.sc"
        measure = build.command("inspect.measure")
        commands = [build.command("joint.drive", joint="Pan", value=0),
                    build.command("joint.drive", joint="Tilt", value=-15), measure,
                    build.command("joint.drive", joint="Tilt", value=0),
                    build.command("joint.drive", joint="Pan", value=90), measure]
        _, _, before, _, _, after = build.cli(model, commands=commands, results=True)
        self.assertEqual(before["body_count"], 3)
        centers = {b["name"]: b["center_of_mass"] for b in after["bodies"]}
        pan = np.array([[0, -1, 0], [1, 0, 0], [0, 0, 1]])
        s, c = np.sin(np.pi / 12), np.cos(np.pi / 12)
        tilt = np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
        pivot = np.array([0, 0, 43.8])
        for body in before["bodies"]:
            name = body["name"]
            point = np.array(body["center_of_mass"])
            if name == "Feet":
                expected = point
            elif name == "RS30X cradle":
                expected = pan @ point
            else:
                expected = pan @ (pivot + tilt @ (point - pivot))
            np.testing.assert_allclose(centers[name], expected, atol=1e-7, rtol=0, err_msg=name)

    def test_edit_outside_active_configuration(self):
        for directory in ("case_SG90", "backpack"):
            shutil.copytree(build.ROOT / directory, self.folder / directory,
                            ignore=shutil.ignore_patterns("*.bak", "*.lock"))
        assembly = self.folder / "SG90.sc"
        shutil.copyfile(build.ROOT / "SG90.sc", assembly)
        child = self.folder / "backpack/backpack_640mah.sc"
        config = [build.command("config.activate", row="640mAh")]
        baseline = build.validate(assembly, False, config)
        nominal = build.validate(child, True)
        wall = next(p["value"] for p in nominal["params"] if p["name"] == "wall")
        changed = self.folder / "edit.sc"
        build.cli(child, "--param", f"wall={wall + 0.1} mm", "--save", changed,
                  commands=[build.command("parameters.list")])
        changed.replace(child)
        updated = build.validate(child, True)
        delta = sum(volumes(updated)) - sum(volumes(nominal))
        self.assertGreater(delta, 0)
        with self.assertRaisesRegex(ValueError, "Stale"):
            build.check_links(assembly, False)
        build.check_links(assembly, True)
        applied = build.validate(assembly, False, config)
        self.assertAlmostEqual(sum(volumes(applied)) - sum(volumes(baseline)), delta, places=4)

    def test_step_displacement(self):
        step = self.folder / "holder.step"
        model = build.ROOT / "backpack/backpack_400mah.sc"
        report = build.cli(model, commands=[build.command("file.export", path=str(step))])
        check_step(step, report)
        report["bodies"][0]["center_of_mass"][0] += 0.1
        with self.assertRaisesRegex(ValueError, "placement"):
            check_step(step, report)

    def test_failed_extrusion(self):
        with self.assertRaisesRegex(RuntimeError, "extrude distance is zero"):
            build.cli(build.ROOT / "backpack/backpack_400mah.sc", "--param", "height=0 mm")

    def test_invalid_solid(self):
        commands = [build.command("sketch.create", plane="XY"),
                    build.command("sketch.line", points=[[0, 0], [2, 0]]),
                    build.command("sketch.finish"),
                    build.command("surface.extrude", curves=["l1"], distance=1)]
        report = build.cli(build.ROOT / "v1/bracket_XL330_b.sc", commands=commands)
        with self.assertRaisesRegex(ValueError, "Invalid solid"):
            volumes(report)

    def test_damaged_mesh(self):
        stl = self.folder / "bracket.stl"
        model = build.ROOT / "v1/bracket_XL330_b.sc"
        report = build.cli(model, commands=[build.command("file.export", path=str(stl))])
        body = report["bodies"][0]
        count = check_stl(stl, body)
        data = stl.read_bytes()
        for x in (0, float("inf"), float("nan")):
            stl.write_bytes(data[:84] + struct.pack("<fff", x, 0, 0) + data[96:])
            with self.assertRaisesRegex(ValueError, "normal"):
                check_stl(stl, body)
        stl.write_bytes(data[:80] + (count - 1).to_bytes(4, "little") + data[134:])
        with self.assertRaisesRegex(ValueError, "Open"):
            check_stl(stl, body)


if __name__ == "__main__":
    unittest.main()
