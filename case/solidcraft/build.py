"""Rebuild Stack-chan cases from linked SolidCraft designs."""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import zipfile
from collections import Counter
from dataclasses import dataclass
from graphlib import TopologicalSorter
from pathlib import Path, PureWindowsPath

import numpy as np

from geometry import check_step, check_stl, require, volumes

ROOT = Path(__file__).resolve().parent
CLI = os.environ.get("SOLIDCRAFT_CLI", "solidcraft-cli")
VERSION = "0.61.0"
REVIEW_ONLY = Path("avatar2/avatar2.sc")
GEAR = Path("v1/gear_XL330.sc")
PACKS = {"400mAh": "400mah", "640mAh": "640mah", "AAA": "aaa", "Casio": "casio_battery"}
CASES = ("RS30X", "SG90", "SCS0009", "XL330")
PUBLIC = [Path(name + ".sc") for name in CASES] + [Path("avatar2/mechanism.sc")]


@dataclass(frozen=True)
class Link:
    part: Path
    row: int | None
    feature: int


def command(name, /, **params):
    return {"command": name, "params": params}


def cli(design, *args, commands=(), results=False, evaluate=False):
    argv = [CLI, "eval"] if evaluate or not commands else [CLI, "run", "-", "--param-check", "strict"]
    if evaluate and commands:
        argv.append("-")
    if results:
        argv.append("--results")
    proc = subprocess.run(
        [*argv, "--in", design.name, "--validation", "each_feature", *args],
        cwd=design.parent, encoding="utf-8", capture_output=True, timeout=300,
        input=json.dumps({"commands": commands}) if commands else None,
    )
    if proc.returncode:
        raise RuntimeError(f"{design}: {proc.stderr or proc.stdout[-2000:]}")
    if proc.stderr:
        print(proc.stderr.strip())
    return json.loads(proc.stdout)


def dependencies(root, roots):
    graph = {}
    pending = list(roots)
    while pending:
        key = pending.pop()
        if key in graph:
            continue
        path = root / key
        require(path.is_file(), f"Missing design {key}")
        require(path.resolve().is_relative_to(root) and not path.is_symlink(), f"Unexpected path {path}")
        with zipfile.ZipFile(path) as archive:
            doc = json.loads(archive.read("document.json"))
        edges = []
        occurrences = Counter(o["component"] for o in doc.get("occurrences", []))
        for component, link in doc.get("links", {}).items():
            child = PureWindowsPath(link["path"])
            require(not child.anchor and ".." not in child.parts, f"Nonlocal link {path}: {child}")
            target = key.parent.joinpath(*child.parts)
            require(target.suffix == ".sc" and (root / target).is_file(), f"Broken link {key} → {target}")
            n = occurrences[int(component)]
            require(n > 0, f"No placement for {target}")
            edges.extend([Link(target, link.get("configuration"), link["feature"])] * n)
        graph[key] = edges
        pending.extend(link.part for link in edges)
    return graph


def check_links(design, refresh):
    links = command("component.links")
    inspect = [links, command("component.update_links"), command("joint.list")]
    before, update, joints = cli(design, commands=inspect, results=True)
    require(not update["failed"] and not update["warnings"], f"{design}: {update}")
    require(joints["joints"] and not any(joints[k] for k in ("errors", "conflicts", "floating")),
            f"Unsolved assembly {design}")
    require(not any(j["suppressed"] for j in joints["joints"]), f"Suppressed joint in {design}")
    movable = {j["name"]: j["type"] for j in joints["joints"] if j["type"] != "rigid"}
    expected = ({"Withdraw insert": "slider"} if design.name == "feet.sc"
                else {"Pan": "revolute", "Tilt": "revolute"})
    require(movable == expected, f"Missing or unexpected motion in {design}: {movable}")
    stale = [link["path"] for link in before["links"] if link["changed"] is not False]
    if stale or update["updated"]:
        require(refresh, f"Stale {design}: {stale}. Rebuild with --refresh and include the updated parents.")
        save = command("file.save", path=design.name, cache=False, linked_bodies=False)
        cli(design, commands=[command("component.update_links"), save], results=True)
        return check_links(design, False)
    require(before["links"] and all(link["found"] is True for link in before["links"]),
            f"Unresolved links in {design}")
    require(len(update["unchanged"]) == len(before["links"]), f"Incomplete update in {design}")


def validate(design, native, config=()):
    report = cli(design, commands=config, evaluate=True)
    volumes(report)
    require(report["timeline"] and not any(f["error"] or f["rolled_back"] for f in report["timeline"]),
            f"Failed or rolled back feature in {design}")
    require(not any(p["error"] for p in report["params"]), f"Invalid parameter in {design}")
    if native:
        require(report["params"] and report["sketches"], f"Missing editable design {design}")
        require(all(f["type"] != "BaseFeature" for f in report["timeline"]), f"Imported body in {design}")
        for sketch in report["sketches"]:
            require(sketch["status"] == "solved" and sketch["dof"] == 0,
                    f"{design}: underconstrained {sketch['name']}")
    return report


def variants(key):
    if key == GEAR:
        yield key.with_suffix(""), "Standard"
        yield key.with_stem(key.stem + "_narrow").with_suffix(""), "Narrow"
    elif key.stem in CASES:
        for row, name in PACKS.items():
            yield Path("assemblies") / key.stem / name, row
    else:
        yield key.with_suffix(""), None


def check_assembly(key, links, report, measured, row=None):
    active = {f["id"] for f in report["timeline"] if not f["suppressed"]}
    used = [link for link in links if link.feature in active]
    if key.stem in CASES:
        packs = [link.part.stem for link in used if link.part.parent.name == "backpack"]
        require(len(used) == 2 and len(packs) == 1, f"Select exactly one backpack in {key}")
        if row:
            require(packs[0] == f"backpack_{PACKS[row]}", f"Incorrect pack in {key}, row {row}")
    else:
        require(len(used) == len(links), f"Suppressed link in {key}")
    expected = sorted(v for link in used for v in measured[link.part, link.row])
    actual = volumes(report)
    require(len(expected) == len(actual) and np.allclose(actual, expected, rtol=1e-6),
            f"Parent geometry does not match children in {key}, row {row}")


def export(design, folder, name, config, report, assembly):
    folder.mkdir(exist_ok=True, parents=True)
    step = folder / f"{name}.step"
    require(not step.exists(), f"Duplicate STEP {step}")
    steps = config + [command("file.export", path=str(step))]
    stls = []
    if not assembly:
        for body in report["bodies"]:
            suffix = ""
            if report["body_count"] > 1:
                suffix = {"front": "_f", "rear": "_b"}[body["name"].split()[-1]]
            stl = folder / f"{name}{suffix}.stl"
            require(not stl.exists() and stl not in [s for s, _ in stls], f"Duplicate STL {stl}")
            stls.append((stl, body))
            mesh = {"chord": 0.004} if name == "backpack_casio_battery" else {"quality": "fine"}
            steps.append(command("file.export", path=str(stl), bodies=[body["name"]], **mesh))
    built = cli(design, commands=steps)
    require(np.allclose(volumes(built), volumes(report), rtol=1e-8), f"Rebuild drift in {design}")
    check_step(step, report)
    triangles = sum(check_stl(path, body) for path, body in stls)
    print(f"{folder.name}/{step.name}: {report['body_count']} solids, {sum(volumes(report)):.6f} mm³, {triangles} triangles",
          flush=True)


def build(root, output, refresh=False):
    version = subprocess.check_output([CLI, "--version"], encoding="utf-8").strip()
    require(version == f"solidcraft-cli {VERSION}", f"Expected CLI {VERSION}, got {version}")
    public = dependencies(root, PUBLIC)
    require(all(key != REVIEW_ONLY and "references" not in key.parts for key in public),
            "Distribution depends on review-only geometry")
    graph = public
    measured = {}
    order = {key: [link.part for link in edges] for key, edges in graph.items()}
    for key in TopologicalSorter(order).static_order():
        design = root / key
        children = graph[key]
        if children:
            check_links(design, refresh)
        report = validate(design, not children)
        measured[key, None] = volumes(report)
        if children:
            for link in children:
                selected = (link.part, link.row)
                if selected not in measured:
                    config = [command("config.activate", row=link.row)]
                    measured[selected] = volumes(validate(root / link.part, True, config))
            check_assembly(key, children, report, measured)
        source = output / "solidcraft" / key
        source.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(design, source)
        for path, row in variants(key):
            config = [command("config.activate", row=row)] if row else []
            variant = validate(design, not children, config) if row else report
            if row and children:
                check_assembly(key, children, variant, measured, row)
            export(design, output / path.parent, path.name, config, variant, bool(children))
    require(dependencies(output / "solidcraft", PUBLIC) == public, "Packaged links changed")


def package(folder, target):
    for doc in ["README.md", "verification.md"]:
        text = (ROOT / doc).read_text(encoding="utf-8")
        (folder / doc).write_text(text, encoding="utf-8", newline="\n")
    license_text = (ROOT.parents[1] / "LICENSE").read_text(encoding="utf-8")
    (folder / "LICENSE").write_text(license_text, encoding="utf-8", newline="\n")
    paths = sorted(p for p in folder.rglob("*") if p.is_file())
    hashes = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(folder).as_posix()}" for p in paths]
    sums = folder / "SHA256SUMS.txt"
    sums.write_text("\n".join(hashes) + "\n", encoding="utf-8", newline="\n")
    with zipfile.ZipFile(target, "w") as archive:
        for p in [*paths, sums]:
            info = zipfile.ZipInfo(p.relative_to(folder).as_posix())
            archive.writestr(info, p.read_bytes(), compress_type=zipfile.ZIP_DEFLATED)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--refresh", action="store_true", help="Save stale parent links in the source tree")
    parser.add_argument("--out", type=Path, required=True, help="Destination ZIP")
    args = parser.parse_args()
    target = args.out.resolve()
    require(target.suffix == ".zip" and not target.is_relative_to(ROOT), "Write the ZIP outside the source tree")
    target.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        stage = Path(tmp)
        output = stage / "distribution"
        build(ROOT, output, args.refresh)
        package(output, stage / "cases.zip")
        (stage / "cases.zip").replace(target)
    print(target)


if __name__ == "__main__":
    main()
