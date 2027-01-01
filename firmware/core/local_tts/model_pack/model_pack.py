#!/usr/bin/env python3
"""Validate pinned, operator-provided models; optionally prepare a new local content directory."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile

CATALOG = Path(__file__).with_name("catalog.json")


def catalog():
    return json.loads(CATALOG.read_text(encoding="utf-8"))


def render_header(data):
    def enum_name(model_id):
        return model_id.replace("-", "_")

    lines = ["#pragma once", "#include <cstddef>", "#include <cstdint>", "",
             "namespace stackchan::local_tts_pack {",
             "enum class ModelId : uint8_t { " + ", ".join(enum_name(m["id"]) for m in data["models"]) + " };",
             "struct Model { ModelId id; const char* filename; size_t bytes; uint8_t sha256[32]; };",
             'inline constexpr char directory[] = "' + data["sd_directory"] + '";',
             "inline constexpr Model models[] = {"]
    for m in data["models"]:
        digest = ", ".join("0x" + m["sha256"][i:i + 2] for i in range(0, 64, 2))
        lines.append('    {ModelId::' + enum_name(m["id"]) + ', "' + m["file"] + '\", ' + str(m["bytes"]) + ', {' + digest + '}},')
    lines += ["};", "struct Profile { ModelId voice, reading, auxiliary; };", "inline constexpr Profile profiles[] = {"]
    for ids in data["profiles"].values():
        lines.append("    {" + ", ".join("ModelId::" + enum_name(model_id) for model_id in ids) + "},")
    lines += ["};", "} // namespace stackchan::local_tts_pack", ""]
    return "\n".join(lines)


def check_blob(path, spec):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return "missing"
    if not stat.S_ISREG(info.st_mode):
        return "not-regular-file"
    if info.st_size != spec["bytes"]:
        return "size-mismatch"
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(65536):
            digest.update(chunk)
    return "ok" if digest.hexdigest() == spec["sha256"] else "sha256-mismatch"


def inspect_pack(directory, data):
    statuses = {m["id"]: check_blob(directory / m["file"], m) for m in data["models"]}
    available = {
        profile: all(statuses[model_id] == "ok" for model_id in ids)
        for profile, ids in data["profiles"].items()
    }
    return {"models": statuses, "profiles": available}


def verify_sources(roots, data):
    for name, revision in data["upstream"].items():
        root = roots[name]
        git = lambda *args: subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()
        if git("rev-parse", "HEAD") != revision or git("status", "--porcelain"):
            raise ValueError(f"{name}: expected clean pinned checkout {revision}")
    for m in data["models"]:
        status = check_blob(roots[m["source"]] / "models" / m["file"], m)
        if status != "ok":
            raise ValueError(f'{m["id"]}: {status}')
    yomi = next(m for m in data["models"] if m["id"] == "yomi")
    if check_blob(roots["mame"] / "models" / yomi["file"], yomi) != "ok":
        raise ValueError("mame yomi is not identical to the pinned common model")


def stage_pack(roots, output, data):
    verify_sources(roots, data)
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".stackchan-model-pack-", dir=output.parent) as temporary:
        stage = Path(temporary) / "v1"
        stage.mkdir()
        for m in data["models"]:
            shutil.copyfile(roots[m["source"]] / "models" / m["file"], stage / m["file"])
        for source, root in roots.items():
            notices = stage / "licenses" / source
            notices.mkdir(parents=True)
            for name in ("LICENSE", "NOTICE"):
                shutil.copyfile(root / name, notices / name)
            shutil.copytree(root / "LICENSES", notices / "LICENSES")
        if not all(inspect_pack(stage, data)["profiles"].values()):
            raise ValueError("staged model verification failed")
        if output.exists() or output.is_symlink():
            raise FileExistsError(output)
        stage.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("emit-header")
    local = sub.add_parser("verify-pack")
    local.add_argument("directory", type=Path)
    for command in ("verify-sources", "stage"):
        task = sub.add_parser(command)
        task.add_argument("--kome", required=True, type=Path)
        task.add_argument("--mame", required=True, type=Path)
        if command == "stage":
            task.add_argument("--output", required=True, type=Path, help="new local content directory (not an existing pack)")
    args = parser.parse_args()
    data = catalog()
    if args.command == "emit-header":
        print(render_header(data), end="")
        return 0
    if args.command == "verify-pack":
        result = inspect_pack(args.directory, data)
        print(json.dumps(result, indent=2))
        return 0 if result["profiles"]["kome-min"] else 1
    roots = {"kome": args.kome, "mame": args.mame}
    if args.command == "stage":
        stage_pack(roots, args.output, data)
    else:
        verify_sources(roots, data)
    print("Pinned models verified; no network or device used.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
