"""Enforce Stack-chan IDF directory, dependency, header, and documentation invariants."""

import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT.parents[1]
REPO = FIRMWARE.parent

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
        if exclude_tests:
            dirnames[:] = [d for d in dirnames if d != "tests"]
        dirnames.sort()
        for filename in sorted(filenames):
            path = Path(dirpath) / filename
            if path.suffix in CPP_SUFFIXES:
                yield path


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


def check_invariants() -> list[str]:
    errors: list[str] = []
    roots = include_roots()
    check_core_boundary(roots, errors)
    check_abi_boundary(roots, errors)
    check_host_boundary(roots, errors)
    check_production_sdk_boundary(roots, errors)
    check_sdk_layer_boundary(roots, errors)
    check_header_collisions(errors)
    check_directory_structure(errors)
    check_markdown_links(errors)
    return errors


def main() -> int:
    errors = check_invariants()
    if errors:
        for err in errors:
            print(f"ERROR: {err}", file=sys.stderr)
        return 1
    print("All 8 layout invariants passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
