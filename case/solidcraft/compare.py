"""Measure nominal STEP migration fidelity. Run separately from design changes."""

import argparse
import csv
import hashlib
import math
import tempfile
import zipfile
from pathlib import Path

import numpy as np
from OCP.BRepAdaptor import BRepAdaptor_Curve, BRepAdaptor_Surface
from OCP.BRepBuilderAPI import BRepBuilderAPI_MakeVertex
from OCP.BRepClass import BRepClass_FaceClassifier
from OCP.BRepExtrema import BRepExtrema_DistShapeShape
from OCP.GeomAbs import GeomAbs_Cylinder, GeomAbs_Line, GeomAbs_Plane
from OCP.gp import gp_Pnt, gp_Pnt2d
from OCP.TopAbs import TopAbs_EDGE, TopAbs_FACE, TopAbs_IN
from OCP.TopExp import TopExp_Explorer
from OCP.TopLoc import TopLoc_Location
from OCP.TopoDS import TopoDS, TopoDS_Iterator

import build
from geometry import bounds, read_step, require, volume


def children(shape):
    it = TopoDS_Iterator(shape)
    while it.More():
        yield it.Value()
        it.Next()


def public_steps(case):
    graph = build.dependencies(build.ROOT, build.PUBLIC)
    expected = {path.with_suffix(".step") for key, links in graph.items()
                if not links and key.parts[0] != "avatar2" for path, _ in build.variants(key)}
    actual = {p.relative_to(case) for p in case.glob("*/*.step")
              if p.parent.name in ("v1", "backpack") or p.parent.name.startswith("case_")}
    require(expected == actual and len(expected) == 21,
            f"Expected 21 public STEP files. Missing: {expected - actual}, unexpected: {actual - expected}")
    return sorted(expected)


def references(avatar):
    case = build.ROOT.parent
    paths = public_steps(case)
    if avatar:
        digest = hashlib.sha256(avatar.read_bytes()).hexdigest()
        require(digest == "66799480fea738db0b158981d3b0a1cb5c23fc47213b50037201336676445449",
                "Expected the original avatar2 v52 STEP")
        parts = list(children(read_step(avatar)))
        bracket = list(children(parts[8]))[2]
        for name, part in [("feet", parts[2]), ("bracket_rs30x", bracket), ("shell2", parts[9])]:
            yield f"avatar2/{name}.step", part.Located(TopLoc_Location())
    for path in paths:
        yield path.as_posix(), read_step(case / path)


def entities(shape, kind):
    it = TopExp_Explorer(shape, kind)
    while it.More():
        yield TopoDS.Face(it.Current()) if kind == TopAbs_FACE else TopoDS.Edge(it.Current())
        it.Next()


def surfaces(faces):
    planes, cylinders = [], []
    for face in faces:
        surf = BRepAdaptor_Surface(face)
        if surf.GetType() not in (GeomAbs_Plane, GeomAbs_Cylinder):
            continue
        is_plane = surf.GetType() == GeomAbs_Plane
        obj = surf.Plane() if is_plane else surf.Cylinder()
        point = np.array(obj.Location().Coord())
        axis = np.array(obj.Axis().Direction().Coord())
        if axis[np.flatnonzero(abs(axis) > 1e-4)[0]] < 0:
            axis *= -1
        if is_plane:
            planes.append([*axis, point @ axis])
        else:
            center = point - (point @ axis) * axis
            cylinders.append([*axis, *center, obj.Radius()])
    return np.array(planes), np.array(cylinders)


def offsets(source, target, size):
    delta = np.zeros(size)
    for a in source:
        matches = target[np.linalg.norm(target[:, :3] - a[:3], axis=1) < 1e-5]
        require(len(matches), f"Missing support direction {a[:3]}")
        errors = abs(matches[:, 3:] - a[3:])
        delta = np.maximum(delta, errors[np.argmin(np.max(errors, axis=1))])
    return delta


def samples(shape, faces):
    points = set()
    for edge in entities(shape, TopAbs_EDGE):
        curve = BRepAdaptor_Curve(edge)
        count = 3 if curve.GetType() == GeomAbs_Line else 5
        for t in np.linspace(curve.FirstParameter(), curve.LastParameter(), count):
            points.add(curve.Value(t).Coord())
    for face in faces:
        surf = BRepAdaptor_Surface(face)
        for x, y in [(0.5, 0.5), (0.3, 0.25), (0.7, 0.75), (0.1, 0.8), (0.9, 0.2)]:
            u = (1-x)*surf.FirstUParameter() + x*surf.LastUParameter()
            v = (1-y)*surf.FirstVParameter() + y*surf.LastVParameter()
            if BRepClass_FaceClassifier(face, gp_Pnt2d(u, v), 1e-7).State() == TopAbs_IN:
                points.add(surf.Value(u, v).Coord())
                break
    return np.unique(np.round(list(points), 9), axis=0)


def distance(points, faces):
    boxes = np.array([bounds(face) for face in faces])
    worst = 0
    for point in points:
        vertex = BRepBuilderAPI_MakeVertex(gp_Pnt(*point)).Vertex()
        lower = np.max(np.maximum(boxes[:, :3] - point, point - boxes[:, 3:]), axis=1)
        best = math.inf
        for i in np.argsort(lower):
            if lower[i] > best + 1e-6 or best < 1e-8:
                break
            dist = BRepExtrema_DistShapeShape(vertex, faces[i])
            if dist.IsDone():
                best = min(best, dist.Value())
        worst = max(worst, best)
    return worst


def compare(name, source, output):
    shapes = (source, output)
    faces = [list(entities(shape, TopAbs_FACE)) for shape in shapes]
    supports = [surfaces(fs) for fs in faces]
    points = [samples(shape, fs) for shape, fs in zip(shapes, faces)]
    plane = center = radius = deviation = 0
    for i, j in [(0, 1), (1, 0)]:
        planes, cylinders = supports[i]
        plane = max(plane, offsets(planes, supports[j][0], 1)[0])
        diff = offsets(cylinders, supports[j][1], 4)
        center = max(center, np.linalg.norm(diff[:3]))
        radius = max(radius, diff[3])
        deviation = max(deviation, distance(points[i], faces[j]))
    delta = volume(output) - volume(source)
    bbox = np.max(abs(bounds(source) - bounds(output)))
    return dict(part=name, source_mm3=volume(source), delta_mm3=delta, bbox_mm=bbox, axis_mm=center,
                radius_mm=radius, plane_mm=plane, samples=sum(map(len, points)), surface_mm=deviation)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--avatar", type=Path, help="Also compare the three components in avatar2-v52.step")
    parser.add_argument("--csv", type=Path, required=True)
    args = parser.parse_args()
    failed = []
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(args.archive) as archive, \
            args.csv.open("w", newline="", encoding="utf-8") as out:
        writer = None
        for name, source in references(args.avatar):
            path = Path(tmp) / "export.step"
            path.write_bytes(archive.read(name))
            row = compare(name, source, read_step(path))
            if writer is None:
                writer = csv.DictWriter(out, fieldnames=row)
                writer.writeheader()
            writer.writerow(row)
            out.flush()
            print(name, row["delta_mm3"], row["surface_mm"], flush=True)
            if (max(row[k] for k in ["bbox_mm", "axis_mm", "radius_mm", "plane_mm"]) > 0.001
                    or row["surface_mm"] > 0.01 or abs(row["delta_mm3"]) > row["source_mm3"] * 0.0001):
                failed.append(name)
    require(not failed, f"Recheck geometry: {failed}")


if __name__ == "__main__":
    main()
