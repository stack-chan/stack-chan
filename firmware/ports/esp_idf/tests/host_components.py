"""Check the CoreS3 dependency boundary in a configured ESP-IDF project."""

import json
import sys
from pathlib import Path


def verify(build: Path):
    project = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
    components = project["build_component_info"]
    port = Path(project["project_path"])
    errors = []
    for name, component in components.items():
        if name.split("__")[-1].lower() in {"m5unified", "m5gfx", "stackchan-idf"}:
            errors.append(f"Legacy component {name} is linked")
        for path in [component["dir"], *component["sources"], *component["include_dirs"]]:
            if ".upstream" in Path(path).parts:
                errors.append(f"{name} still uses the old checkout at {path}")
                break

    for name in ("board", "jtts", "scs_servo"):
        if name not in components or Path(components[name]["dir"]) != port / "components" / name:
            errors.append(f"Expected a local {name} component")
    for name in ("board", "voice"):
        component = components.get(name, {})
        if "LovyanHAL" not in component.get("reqs", []) + component.get("priv_reqs", []):
            errors.append(f"{name} must use LovyanHAL")
    if errors:
        raise SystemExit("\n".join(errors))
    print("CoreS3 uses LovyanHAL and local board, speech and servo components")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
