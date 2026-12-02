"""Enforce Stack-chan IDF directory, dependency, header, and documentation invariants."""

import json
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT.parents[1]
REPO = FIRMWARE.parent
MODDABLE_PORT = FIRMWARE / "ports/moddable"
SKIP_DIRS = {"node_modules", "dist", "dist-tests", "dist-architecture"}

CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inc"}
HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx"}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.MULTILINE)
ESP_PLATFORM_RE = re.compile(
    r"^\s*#\s*(?:ifdef|ifndef|if|elif)\b[^\n]*\bESP_PLATFORM\b",
    re.MULTILINE,
)
MD_LINK_RE = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
FENCE_RE = re.compile(r"```.*?```", re.DOTALL)


def iter_cpp_files(base: Path, *, exclude_tests: bool = False):
    if not base.exists():
        return
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = [
            d
            for d in dirnames
            if d not in SKIP_DIRS and (not exclude_tests or d not in {"tests", "__tests__"})
        ]
        dirnames.sort()
        for filename in sorted(filenames):
            path = Path(dirpath) / filename
            if path.suffix in CPP_SUFFIXES:
                yield path


def iter_moddable_manifests(base: Path, *, production_only: bool = False):
    if not base.exists():
        return
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = [
            d
            for d in dirnames
            if d not in SKIP_DIRS and (not production_only or d not in {"tests", "__tests__"})
        ]
        dirnames.sort()
        for filename in sorted(filenames):
            if not filename.endswith(".json"):
                continue
            if not (
                filename == "manifest.json"
                or filename.startswith("manifest_")
                or filename.endswith(".manifest.json")
            ):
                continue
            if production_only and filename == "manifest.test.json":
                continue
            yield Path(dirpath) / filename


def collect_json_strings(value) -> list[str]:
    if isinstance(value, str):
        return [value]
    if isinstance(value, list):
        strings: list[str] = []
        for item in value:
            strings.extend(collect_json_strings(item))
        return strings
    if isinstance(value, dict):
        strings = []
        for item in value.values():
            strings.extend(collect_json_strings(item))
        return strings
    return []


def include_roots() -> list[Path]:
    roots = [
        FIRMWARE / "core/include",
        FIRMWARE / "core/expression/avds",
        FIRMWARE / "core",
        FIRMWARE / "abi/include",
        FIRMWARE / "runtime",
        ROOT / "target",
        FIRMWARE / "drivers",
        ROOT / "main",
        FIRMWARE / "sdk/core/include",
        FIRMWARE / "sdk/providers/include",
    ]
    components = ROOT / "components"
    if components.is_dir():
        roots.extend(sorted(components.glob("*/include")))
        roots.extend(sorted(p for p in components.iterdir() if p.is_dir()))
    return roots


def resolve_include(src: Path, delimiter: str, target: str, roots: list[Path]) -> list[Path]:
    resolved: list[Path] = []
    seen: set[Path] = set()
    if delimiter == '"':
        local = (src.parent / target).resolve()
        if local.exists():
            resolved.append(local)
            seen.add(local)
            return resolved
    for root in roots:
        candidate = (root / target).resolve()
        if candidate.exists() and candidate not in seen:
            resolved.append(candidate)
            seen.add(candidate)
    return resolved


def check_includes(
    files,
    forbidden_roots: tuple[Path, ...],
    roots: list[Path],
    label: str,
    errors: list[str],
    *,
    allowed: set[Path] | None = None,
) -> None:
    for path in files:
        text = path.read_text(encoding="utf8", errors="replace")
        for delimiter, target in INCLUDE_RE.findall(text):
            for resolved in resolve_include(path, delimiter, target, roots):
                if any(resolved.is_relative_to(bad) for bad in forbidden_roots):
                    if allowed and resolved in allowed and ".." not in target:
                        continue
                    errors.append(
                        f"{label}: {path.relative_to(REPO)} includes {target!r} -> "
                        f"{resolved.relative_to(REPO)}"
                    )


def check_core_boundary(roots: list[Path], errors: list[str]) -> None:
    check_includes(
        iter_cpp_files(FIRMWARE / "core"),
        (
            FIRMWARE / "abi",
            FIRMWARE / "drivers",
            FIRMWARE / "runtime",
            FIRMWARE / "sdk",
            FIRMWARE / "packages",
            FIRMWARE / "ports",
            FIRMWARE / "vendor",
        ),
        roots,
        "core boundary",
        errors,
    )


def check_abi_boundary(roots: list[Path], errors: list[str]) -> None:
    abi_dir = FIRMWARE / "abi"
    if abi_dir.exists():
        for path in sorted(abi_dir.rglob("*")):
            if path.is_file() and not path.name.endswith("_abi.h"):
                errors.append(f"abi naming: non-*_abi.h file {path.relative_to(REPO)}")
    check_includes(
        iter_cpp_files(abi_dir),
        (
            FIRMWARE / "core",
            FIRMWARE / "drivers",
            FIRMWARE / "runtime",
            FIRMWARE / "sdk",
            FIRMWARE / "packages",
            FIRMWARE / "ports",
            FIRMWARE / "vendor",
        ),
        roots,
        "abi boundary",
        errors,
    )


def check_host_boundary(roots: list[Path], errors: list[str]) -> None:
    host_files = [
        *iter_cpp_files(FIRMWARE / "drivers"),
        *iter_cpp_files(FIRMWARE / "runtime"),
        *iter_cpp_files(ROOT / "target"),
    ]
    check_includes(
        host_files,
        (ROOT / "main", FIRMWARE / "sdk"),
        roots,
        "host boundary",
        errors,
    )
    # Baseline pre-existing component interfaces still housed under components/*/include.
    allowed_runtime_port_headers = {
        (ROOT / "components/robot_io/include/stackchan/robot_io.hpp").resolve(),
        (ROOT / "components/mod_host/include/stackchan/context.hpp").resolve(),
        (ROOT / "components/mod_loader/include/stackchan/mod_loader.hpp").resolve(),
        (ROOT / "components/expression/include/stackchan/balloon_model.hpp").resolve(),
        (ROOT / "components/expression/include/stackchan/drawer_model.hpp").resolve(),
    }
    check_includes(
        iter_cpp_files(FIRMWARE / "runtime"),
        (FIRMWARE / "ports",),
        roots,
        "runtime->ports boundary",
        errors,
        allowed=allowed_runtime_port_headers,
    )
    for path in iter_cpp_files(FIRMWARE / "runtime"):
        text = path.read_text(encoding="utf8", errors="replace")
        if ESP_PLATFORM_RE.search(text):
            errors.append(f"firmware/runtime ESP_PLATFORM guard: {path.relative_to(REPO)}")


def check_production_sdk_boundary(roots: list[Path], errors: list[str]) -> None:
    prod_files = list(iter_cpp_files(ROOT / "components", exclude_tests=True)) + list(
        iter_cpp_files(ROOT / "main")
    )
    check_includes(
        prod_files,
        (FIRMWARE / "sdk",),
        roots,
        "production->sdk boundary",
        errors,
    )


def check_sdk_layer_boundary(roots: list[Path], errors: list[str]) -> None:
    check_includes(
        iter_cpp_files(FIRMWARE / "sdk/core"),
        (FIRMWARE / "sdk/providers",),
        roots,
        "sdk/core->sdk/providers boundary",
        errors,
    )


def check_header_collisions(errors: list[str]) -> None:
    collision_roots = (
        FIRMWARE / "core/include/stackchan",
        FIRMWARE / "abi/include/stackchan",
        FIRMWARE / "sdk/core/include/stackchan",
        FIRMWARE / "sdk/providers/include/stackchan",
        FIRMWARE / "runtime",
    )
    by_name: dict[str, list[Path]] = {}
    for root in collision_roots:
        if not root.exists():
            continue
        for path in sorted(root.rglob("*")):
            if path.is_file() and path.suffix in HEADER_SUFFIXES:
                by_name.setdefault(path.name, []).append(path)
    for name, paths in sorted(by_name.items()):
        if len(paths) > 1:
            joined = ", ".join(str(p.relative_to(REPO)) for p in paths)
            errors.append(f"header collision ({name}): {joined}")


def check_directory_structure(errors: list[str]) -> None:
    allowed_packages = {"default_behavior", "examples", "probes", "shared"}
    packages_dir = FIRMWARE / "packages"
    if packages_dir.is_dir():
        actual = {p.name for p in packages_dir.iterdir()}
        unexpected = sorted(actual - allowed_packages)
        if unexpected:
            errors.append(
                f"packages/ top level contains disallowed entries: {', '.join(unexpected)}"
            )
    for obsolete in (
        ROOT / "mods",
        ROOT / "extensions",
        ROOT / "optional",
        FIRMWARE / "sdk/include",
        ROOT / "sdk",
        ROOT / "packages",
    ):
        if obsolete.exists():
            errors.append(f"obsolete directory exists: {obsolete.relative_to(REPO)}")
    tests_dir = ROOT / "tests"
    if tests_dir.is_dir():
        for pattern in ("*.md", "*_cores3.py", "live_webrtc_hil.py"):
            for stray in sorted(tests_dir.glob(pattern)):
                errors.append(f"misplaced top-level test file: {stray.relative_to(REPO)}")


def check_markdown_links(errors: list[str]) -> None:
    md_files = sorted(
        {
            ROOT / "README.md",
            ROOT / "architecture.md",
            ROOT / "quality.md",
            *ROOT.glob("docs/porting/*.md"),
            *ROOT.glob("components/**/README.md"),
            *FIRMWARE.glob("packages/**/README.md"),
        }
    )
    for md in md_files:
        if not md.is_file():
            continue
        body = FENCE_RE.sub("", md.read_text(encoding="utf8"))
        for match in MD_LINK_RE.finditer(body):
            raw = match.group(1).strip()
            target = raw.split(None, 1)[0].strip("<>")
            if target.startswith(("http://", "https://", "mailto:", "#")):
                continue
            rel_part = target.split("#", 1)[0]
            if not rel_part:
                continue
            if not (md.parent / rel_part).resolve().exists():
                errors.append(f"broken markdown link in {md.relative_to(REPO)}: {raw}")


def check_moddable_esp_idf_boundary(roots: list[Path], errors: list[str]) -> None:
    if not MODDABLE_PORT.is_dir():
        errors.append(f"missing Moddable port directory: {MODDABLE_PORT.relative_to(REPO)}")
        return
    check_includes(
        iter_cpp_files(MODDABLE_PORT),
        (ROOT,),
        [*roots, FIRMWARE, REPO, ROOT],
        "moddable->esp_idf boundary",
        errors,
    )
    for manifest in iter_moddable_manifests(MODDABLE_PORT):
        data = json.loads(manifest.read_text(encoding="utf8"))
        for raw in collect_json_strings(data):
            if raw.startswith(("$", "http://", "https://")) or ("/" not in raw and ".." not in raw):
                continue
            for candidate in (
                (manifest.parent / raw).resolve(),
                (FIRMWARE / raw).resolve(),
                (REPO / raw).resolve(),
            ):
                if candidate.is_relative_to(ROOT):
                    errors.append(
                        f"moddable->esp_idf boundary: {manifest.relative_to(REPO)} "
                        f"references {raw!r}"
                    )
                    break


def bridged_core_directories(bridge_dir: Path, errors: list[str]) -> set[Path]:
    core_root = (FIRMWARE / "core").resolve()
    dirs: set[Path] = set()
    if not bridge_dir.is_dir():
        errors.append(f"missing Moddable core bridge directory: {bridge_dir.relative_to(REPO)}")
        return dirs
    for manifest in iter_moddable_manifests(bridge_dir):
        data = json.loads(manifest.read_text(encoding="utf8"))
        for raw in collect_json_strings(data):
            if raw.startswith(("$", "http://", "https://")):
                continue
            resolved = (manifest.parent / raw).resolve()
            if not resolved.is_relative_to(core_root):
                errors.append(
                    f"moddable host/core bridge: {manifest.relative_to(REPO)} target "
                    f"{raw!r} leaves firmware/core"
                )
                continue
            dirs.add(resolved if resolved.is_dir() else resolved.parent)
    return dirs


def check_moddable_core_boundary(errors: list[str]) -> None:
    core_root = (FIRMWARE / "core").resolve()
    host_dir = MODDABLE_PORT / "host"
    bridge_dir = host_dir / "core"
    bridged_dirs = bridged_core_directories(bridge_dir, errors)
    core_headers: dict[str, list[Path]] = {}
    for header in iter_cpp_files(core_root):
        if header.suffix in HEADER_SUFFIXES:
            core_headers.setdefault(header.name, []).append(header.resolve())

    for path in iter_cpp_files(host_dir, exclude_tests=True):
        if path.is_relative_to(bridge_dir):
            continue
        text = path.read_text(encoding="utf8", errors="replace")
        for _delimiter, target in INCLUDE_RE.findall(text):
            if ".." in target or "/" in target:
                candidates = (
                    (path.parent / target).resolve(),
                    (FIRMWARE / target).resolve(),
                    (REPO / target).resolve(),
                )
                subpath_candidate = (core_root / target).resolve()
                if any(c.is_relative_to(core_root) for c in candidates) or (
                    subpath_candidate.is_relative_to(core_root) and subpath_candidate.exists()
                ):
                    errors.append(
                        f"moddable host->core boundary: {path.relative_to(REPO)} "
                        f"directly includes {target!r}"
                    )
                continue
            matches = core_headers.get(target, [])
            if matches and not any(m.parent in bridged_dirs for m in matches):
                errors.append(
                    f"moddable host->core boundary: {path.relative_to(REPO)} includes "
                    f"unbridged core header {target!r}"
                )

    for manifest in iter_moddable_manifests(host_dir, production_only=True):
        if manifest.is_relative_to(bridge_dir):
            continue
        data = json.loads(manifest.read_text(encoding="utf8"))
        for raw in collect_json_strings(data):
            if raw.startswith(("$", "http://", "https://")) or ("/" not in raw and ".." not in raw):
                continue
            rel_resolved = (manifest.parent / raw).resolve()
            if rel_resolved.is_relative_to(core_root) or raw.startswith(
                ("core/", "firmware/core/")
            ):
                errors.append(
                    f"moddable host->core boundary: {manifest.relative_to(REPO)} directly "
                    f"references {raw!r} instead of host/core/*.manifest.json"
                )


def check_invariants() -> tuple[list[str], int]:
    errors: list[str] = []
    roots = include_roots()
    checks = (
        lambda: check_core_boundary(roots, errors),
        lambda: check_abi_boundary(roots, errors),
        lambda: check_host_boundary(roots, errors),
        lambda: check_production_sdk_boundary(roots, errors),
        lambda: check_sdk_layer_boundary(roots, errors),
        lambda: check_moddable_esp_idf_boundary(roots, errors),
        lambda: check_moddable_core_boundary(errors),
        lambda: check_header_collisions(errors),
        lambda: check_directory_structure(errors),
        lambda: check_markdown_links(errors),
    )
    for check in checks:
        check()
    return errors, len(checks)


def main() -> int:
    errors, count = check_invariants()
    if errors:
        for err in errors:
            print(f"ERROR: {err}", file=sys.stderr)
        return 1
    print(f"All {count} layout invariants passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
