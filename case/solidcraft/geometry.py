"""Check the solids and the actual files sent to the slicer."""

from math import isclose, isfinite
from pathlib import Path

import manifold3d
import numpy as np
from OCP.BRepBndLib import BRepBndLib
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepGProp import BRepGProp
from OCP.Bnd import Bnd_Box
from OCP.GProp import GProp_GProps
from OCP.IFSelect import IFSelect_RetDone
from OCP.STEPControl import STEPControl_Reader
from OCP.TopAbs import TopAbs_FACE, TopAbs_SOLID
from OCP.TopExp import TopExp_Explorer


def require(condition, message):
    if not condition:
        raise ValueError(message)


def volumes(report):
    bodies = report["bodies"]
    require(bodies and len(bodies) == report["body_count"], "Missing bodies")
    for body in bodies:
        volume = body["volume_mm3"]
        require(body["closed"] and volume is not None and isfinite(volume) and volume > 0, f"Invalid solid {body['name']}")
    require(not report["total"]["open_bodies_skipped"], "Unmeasured bodies")
    return sorted(body["volume_mm3"] for body in bodies)


def read_step(path):
    reader = STEPControl_Reader()
    require(reader.ReadFile(str(path)) == IFSelect_RetDone, f"Unreadable STEP {path}")
    require(reader.TransferRoots() == reader.NbRootsForTransfer() > 0, f"Missing roots in {path}")
    shape = reader.OneShape()
    require(not shape.IsNull(), f"Empty STEP {path}")
    return shape


def bounds(shape):
    box = Bnd_Box()
    BRepBndLib.AddOptimal_s(shape, box, False, False)
    limits = box.Get()
    return np.array([limits.Xmin, limits.Ymin, limits.Zmin, limits.Xmax, limits.Ymax, limits.Zmax])


def properties(shape):
    props = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, props, 1e-8, True, False)
    return props


def volume(shape):
    return properties(shape).Mass()


def check_step(path: Path, report):
    shape = read_step(path)
    require(BRepCheck_Analyzer(shape).IsValid(), f"Invalid STEP geometry {path}")
    require(not TopExp_Explorer(shape, TopAbs_FACE, TopAbs_SOLID).More(), f"Loose faces in {path}")
    solids = TopExp_Explorer(shape, TopAbs_SOLID)
    matches = {}
    remaining = list(report["bodies"])
    while solids.More():
        require(remaining, f"Extra solid in {path}")
        solid = solids.Current()
        props = properties(solid)
        center = np.array(props.CentreOfMass().Coord())
        distances = [np.linalg.norm(center - b["center_of_mass"]) for b in remaining]
        index = np.argmin(distances)
        body = remaining.pop(index)
        envelope = body["bbox"]
        expected = np.array([*envelope["min"], *envelope["max"]])
        require(distances[index] < 0.001 and np.max(abs(bounds(solid) - expected)) < 0.001,
                f"STEP placement or bounds changed in {path}: {body['name']}")
        require(props.Mass() > 0 and isclose(props.Mass(), body["volume_mm3"], rel_tol=1e-4, abs_tol=1e-6),
                f"STEP volume mismatch in {path}: {body['name']}")
        matches[body["name"]] = solid
        solids.Next()
    require(not remaining and len(matches) == report["body_count"], f"Missing or duplicate solids in {path}")
    return matches


def check_stl(path: Path, body):
    data = path.read_bytes()
    count = int.from_bytes(data[80:84], "little")
    require(count > 0 and len(data) == 84 + count * 50, f"Invalid binary STL size {path}")
    records = np.frombuffer(data, dtype=[("normal", "<f4", 3), ("points", "<f4", (3, 3)),
                                        ("attribute", "<u2")], offset=84)
    corners = records["points"]
    require(np.isfinite(corners).all(), f"Nonfinite vertices in {path}")
    normals = records["normal"].astype(float)
    require(np.isfinite(normals).all() and np.allclose(np.linalg.norm(normals, axis=1), 1, atol=1e-4),
            f"Invalid normal in {path}")
    a, b, c = corners.astype(float).transpose(1, 0, 2)
    cross = np.cross(b - a, c - a)
    require(np.all(np.sum(normals * cross, axis=1) > 0.999 * np.linalg.norm(cross, axis=1)),
            f"Bad winding, normal or area in {path}")
    vertices, indices = np.unique(corners.reshape(-1, 3), axis=0, return_inverse=True)
    faces = indices.reshape(-1, 3).astype(np.uint32)
    start = faces.astype(np.uint64)
    end = np.roll(start, -1, axis=1)
    forward = np.sort((start * len(vertices) + end).ravel())
    reverse = np.sort((end * len(vertices) + start).ravel())
    require(np.array_equal(forward, reverse) and np.all(forward[1:] != forward[:-1]),
            f"Open or multiply shared edge in {path}")
    try:
        solid = manifold3d.Manifold(manifold3d.Mesh(vertices, faces))
    except manifold3d.ManifoldError as exc:
        raise ValueError(f"Open or non-manifold mesh {path}") from exc
    require(solid.status() == manifold3d.Error.NoError and len(solid.decompose()) == 1,
            f"Open, non-manifold or disconnected mesh {path}")
    expected = np.array([body["bbox"]["min"], body["bbox"]["max"]])
    measured = np.array([vertices.min(0), vertices.max(0)])
    require(np.max(abs(measured - expected)) < 0.02, f"Mesh bounds changed {path}")
    require(isclose(solid.volume(), body["volume_mm3"], rel_tol=0.001), f"Mesh volume changed {path}")
    return count
