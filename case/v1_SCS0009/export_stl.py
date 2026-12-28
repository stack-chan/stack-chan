"""Export the v1 SCS0009 parts using SolidCraft CLI 0.61.0."""
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
PARTS = {
    "print": ("feet_SCS0009", "yoke", "pin"),
    "fit": ("rail_fit", "arm_fit"),
    "reference": ("shell", "arm", "panarm", "motor", "screw", "panscrew"),
}


def export(part, outputs):
    commands = [{"command": "file.export", "params": params} for params in outputs]
    subprocess.run(
        ["solidcraft-cli", "run", "-", "--in", f"{part}.sc", "--quiet"],
        input=json.dumps({"commands": commands}),
        text=True,
        cwd=ROOT,
        check=True,
    )


def main():
    with tempfile.TemporaryDirectory(dir=ROOT) as tmp:
        stage = Path(tmp)
        for folder, parts in PARTS.items():
            (stage / folder).mkdir()
            for part in parts:
                export(part, [{"path": str(stage / folder / f"{part}.stl")}])
        export("carrier", [
            {"path": str(stage / "print" / f"{side}.stl"), "bodies": [f"SCS0009 {side}"]}
            for side in ("front", "rear")
        ])
        for mesh in stage.glob("*/*.stl"):
            target = ROOT / mesh.relative_to(stage)
            target.parent.mkdir(exist_ok=True)
            mesh.replace(target)
            print(target.relative_to(ROOT))


if __name__ == "__main__":
    main()
