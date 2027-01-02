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
    profile_order = ("kome-min", "kome", "mame")
    if set(data["profiles"]) != set(profile_order):
        raise ValueError("catalog presets do not match the native TTS contract")
    for name in profile_order:
        ids = data["profiles"][name]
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


def verify_source(name, root, data):
    revision = data["upstream"][name]
    git = lambda *args: subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()
    if (git("rev-parse", "HEAD") != revision
            or git("status", "--porcelain", "--untracked-files=all")
            or git("status", "--porcelain", "--ignored=matching", "--untracked-files=all",
                   "--", "src", "models", "CMakeLists.txt", "Kconfig", "LICENSE", "NOTICE", "LICENSES")):
        raise ValueError(f"{name}: expected clean pinned checkout {revision}")
    if not (root / "CMakeLists.txt").is_file():
        raise ValueError(f"{name}: missing component CMakeLists.txt")
    notice_files(root)
    for model in data["models"]:
        if model["source"] == name or (name == "mame" and model["id"] == "yomi"):
            status = check_blob(root / "models" / model["file"], model)
            if status != "ok":
                raise ValueError(f'{name}/{model["id"]}: {status}')


def verify_sources(roots, data):
    for name in data["upstream"]:
        verify_source(name, roots[name], data)


def prepare_sources(cache, data):
    if cache.is_symlink():
        raise ValueError(f"dependency cache is a symlink: {cache}")
    cache.mkdir(parents=True, exist_ok=True)
    destinations = {name: cache / f"{name}-tts-esp32" for name in data["upstream"]}
    existing = {name: path for name, path in destinations.items() if path.exists() or path.is_symlink()}
    for name, path in existing.items():
        verify_source(name, path, data)
    with tempfile.TemporaryDirectory(prefix=".stackchan-tts-sources-", dir=cache) as temporary:
        roots = {}
        for name, destination in destinations.items():
            if destination.exists() or destination.is_symlink():
                roots[name] = destination
                continue
            staged = Path(temporary) / destination.name
            staged.mkdir()
            def git(*args):
                subprocess.run(["git", "-C", str(staged), *args], check=True)
            git("init", "--quiet")
            git("config", "core.autocrlf", "false")
            git("fetch", "--depth=1", data["repositories"][name], data["upstream"][name])
            git("checkout", "--detach", "--quiet", data["upstream"][name])
            roots[name] = staged
        verify_sources(roots, data)
        for name, destination in destinations.items():
            if roots[name] != destination:
                if destination.exists() or destination.is_symlink():
                    raise FileExistsError(destination)
                roots[name].rename(destination)
    return destinations



def notice_files(root):
    paths = [root / "LICENSE", root / "NOTICE"]
    directory = root / "LICENSES"
    if directory.is_symlink() or not directory.is_dir():
        raise ValueError(f"missing license directory: {directory}")
    extras = sorted(directory.rglob("*"))
    paths += [path for path in extras if not path.is_dir() or path.is_symlink()]
    if len(paths) == 2:
        raise ValueError(f"empty license directory: {directory}")
    for path in paths:
        if path.is_symlink() or not path.is_file() or not path.stat().st_size:
            raise ValueError(f"invalid license record: {path}")
    return paths


def copy_notices(roots, output):
    for source, root in roots.items():
        for file in notice_files(root):
            target = output / source / file.relative_to(root)
            parent = output
            for part in target.relative_to(output).parts[:-1]:
                parent /= part
                if parent.is_symlink():
                    raise ValueError(f"notice destination is a symlink: {parent}")
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists() or target.is_symlink():
                if target.is_symlink() or not target.is_file() or target.read_bytes() != file.read_bytes():
                    raise ValueError(f"existing notice does not match the pinned source: {target}")
            else:
                shutil.copyfile(file, target)


def stage_notices(roots, output, data):
    verify_sources(roots, data)
    if output.is_symlink():
        raise ValueError(f"notice destination is a symlink: {output}")
    copy_notices(roots, output)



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
        copy_notices(roots, stage / "licenses")
        if not all(inspect_pack(stage, data)["profiles"].values()):
            raise ValueError("staged model verification failed")
        if output.exists() or output.is_symlink():
            raise FileExistsError(output)
        stage.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("emit-header")
    prepare = sub.add_parser("prepare-sources", help="explicitly fetch missing pinned checkouts")
    prepare.add_argument("--cache", required=True, type=Path)
    local = sub.add_parser("verify-pack")
    local.add_argument("directory", type=Path)
    for command in ("verify-sources", "stage", "stage-notices"):
        task = sub.add_parser(command)
        task.add_argument("--kome", required=True, type=Path)
        task.add_argument("--mame", required=True, type=Path)
        if command in ("stage", "stage-notices"):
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
    if args.command == "prepare-sources":
        print(json.dumps({name: str(root) for name, root in prepare_sources(args.cache, data).items()}, indent=2))
        return 0
    roots = {"kome": args.kome, "mame": args.mame}
    if args.command == "stage":
        stage_pack(roots, args.output, data)
    elif args.command == "stage-notices":
        stage_notices(roots, args.output, data)
    else:
        verify_sources(roots, data)
    print("Pinned models verified; no network or device used.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
