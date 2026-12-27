"""Check changed Stack-chan IDF sources, or audit all tracked sources with --all."""

import argparse
import json
import os
import re
import runpy
import shlex
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from functools import cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT.parents[1]
REPO = FIRMWARE.parent
ABI = FIRMWARE / "abi"
CORE = FIRMWARE / "core"
CORE_AVDS = CORE / "expression/avds"
DRIVERS = FIRMWARE / "drivers"
RUNTIME = FIRMWARE / "runtime"
TARGET = ROOT / "target"
SDK = FIRMWARE / "sdk"
PACKAGES = FIRMWARE / "packages"
CPP = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
HEADERS = {".h", ".hh", ".hpp", ".hxx"}
# Vendored parsers and QR generation retain their upstream licenses and formatting.
AVATAR = ROOT / "examples/avatar3d"
VENDORED = (
    AVATAR / "main/vendor",
    PACKAGES / "examples/podcast/xml",
    PACKAGES / "examples/stackchan_ai_client/vendor",
    CORE_AVDS / "vendor/freetype",
)
RUFF = "0.17.6"
ESP_LLVM = "19.1.2"
NECK_REGISTERS = ROOT / "tests/mimic_pair_hil/registers"
SOFTAP_FIXTURE = ROOT / "tests/fixtures/wifi_softap"
PODCAST_TESTS = PACKAGES / "examples/podcast/tests"


def git(*args):
    return subprocess.check_output(["git", *args], cwd=REPO)


def paths(output):
    return [REPO / os.fsdecode(name) for name in output.split(b"\0") if name]


def selection(base, whole):
    prefix = ROOT.relative_to(REPO).as_posix() + "/"
    roots = (
        prefix,
        ABI.relative_to(REPO),
        CORE.relative_to(REPO),
        DRIVERS.relative_to(REPO),
        RUNTIME.relative_to(REPO),
        SDK.relative_to(REPO),
        PACKAGES.relative_to(REPO),
    )
    files = paths(git("ls-files", "-z", "--", *roots))
    untracked = set(paths(git("ls-files", "--others", "--exclude-standard", "-z", "--", *roots)))
    files.extend(untracked)
    if not whole:
        # Existing sources start participating when the gate is first added, even when
        # the initial PR was forked before the ESP-IDF port existed.
        adoption = (
            git("log", "--diff-filter=A", "--format=%H", "-1", "HEAD", "--", prefix + ".clang-tidy")
            .decode()
            .strip()
            if invoke(["git", "rev-parse", "--verify", "--quiet", "HEAD"], cwd=REPO).returncode == 0
            else ""
        )
        base = git("rev-parse", "--verify", "--end-of-options", base).decode().strip()
        if adoption:
            parent = invoke(["git", "rev-parse", "--verify", "--quiet", adoption + "^"], cwd=REPO)
            if (
                parent.returncode == 0
                and invoke(
                    ["git", "merge-base", "--is-ancestor", base, parent.stdout.strip()], cwd=REPO
                ).returncode
                == 0
            ):
                base = parent.stdout.strip()
        base = git("rev-parse", "--verify", "--end-of-options", base + "^{tree}").decode().strip()
        root_paths = [REPO / root for root in roots]
        changed = {
            path
            for path in paths(
                git(
                    "-c",
                    "diff.renameLimit=10000",
                    "diff",
                    "--find-renames",
                    "--name-only",
                    "--diff-filter=ACMRT",
                    "-z",
                    base,
                )
            )
            if any(path.is_relative_to(root) for root in root_paths)
        }
        files = sorted(changed | untracked)
        renamed = git(
            "-c",
            "diff.renameLimit=10000",
            "diff",
            "--find-renames",
            "--diff-filter=R",
            "--name-status",
            "-z",
            base,
        ).split(b"\0")
        origins = {
            REPO / os.fsdecode(new): os.fsdecode(old)
            for old, new in zip(renamed[1::3], renamed[2::3], strict=True)
            if any((REPO / os.fsdecode(new)).is_relative_to(root) for root in root_paths)
        }
    result = {}
    for path in sorted(set(files)):
        if (
            not path.is_file()
            or path.suffix not in CPP | {".py"}
            or any(parent in path.parents for parent in VENDORED)
        ):
            continue
        if whole or path in untracked:
            result[path] = []
            continue
        output = git(
            "diff",
            "--find-renames",
            "-U0",
            "--no-color",
            "--no-ext-diff",
            "--no-textconv",
            base,
            "--",
            path.relative_to(REPO),
            *([origins[path]] if path in origins else []),
        )
        spans = []
        for start, count in re.findall(rb"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@", output, re.M):
            start, length = int(start), int(count or b"1")
            # A deletion can introduce a syntax or control-flow error at the remaining boundary.
            spans.append((max(1, start), max(1, start + max(1, length) - 1)))
        if spans:
            result[path] = spans
    return result


def invoke(args, *, cwd=ROOT):
    return subprocess.run(
        args,
        cwd=cwd,
        text=True,
        encoding="utf8",
        errors="replace",
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )


def require(name, version):
    found = shutil.which(name)
    if not found:
        raise RuntimeError(f"{name} missing; see quality.md")
    result = invoke([found, "--version"])
    if (
        result.returncode
        or not re.search(r"\b" + re.escape(version) + r"\b", result.stdout)
        or (name.startswith("clang-") and "Espressif" not in result.stdout)
    ):
        raise RuntimeError(f"expected {name} {version}, got {result.stdout.strip()}")
    return found


def check_python(path, spans, ruff, fix_format, lint=True):
    messages = []
    # Ruff range end positions are exclusive; apply later hunks first when editing.
    for region in reversed(spans or [None]):
        command = [ruff, "format", "--config", str(ROOT / "ruff.toml")]
        if not fix_format:
            command.append("--check")
        if region:
            command.extend(["--range", f"{region[0]}:1-{region[1] + 1}:1"])
        result = invoke([*command, str(path)])
        if result.returncode:
            messages.append(result.stdout)
    if not lint:
        return messages
    result = invoke(
        [ruff, "check", "--config", str(ROOT / "ruff.toml"), "--output-format", "json", str(path)]
    )
    if result.returncode not in (0, 1):
        return messages + [result.stdout]
    for issue in json.loads(result.stdout):
        first, last = issue["location"]["row"], issue["end_location"]["row"]
        if (
            not spans
            or issue["code"] in ("invalid-syntax", "E999")
            or any(first <= end and last >= start for start, end in spans)
        ):
            messages.append(f"{path.relative_to(REPO)}:{first}: {issue['code']} {issue['message']}")
    return messages


def format_cpp(path, spans, binary, fix):
    command = [binary, "--style=file:" + str(ROOT / ".clang-format")]
    command += ["-i"] if fix else ["--dry-run", "--Werror"]
    command += [f"--lines={a}:{b}" for a, b in spans]
    result = invoke([*command, str(path)])
    return [result.stdout] if result.returncode else []


def is_guest(path):
    if path.is_relative_to(ROOT):
        relative = path.relative_to(ROOT)
        if relative.parts[0] != "tests":
            return False
        if path.name == "mod.cpp":
            return True
        return relative.parts[:2] == ("tests", "installed_mod") and (
            path.stem.endswith("_mod")
            or path.stem
            in {"fail_context", "crc_probe", "unsupported_abi", "user_context", "boot_failure"}
        )
    if not (path.is_relative_to(PACKAGES) or path.is_relative_to(SDK)):
        return False
    relative = path.relative_to(FIRMWARE)
    return (
        "tests" not in relative.parts
        and path.stem != "reference"
        and (path.suffix in HEADERS or "test" not in path.stem.lower())
    )


def is_hardware(path):
    if path == AVATAR / "main/main.cpp":
        return True
    if path == ROOT / "tests/sd_card/probe.cpp":
        return True
    if path.parent == NECK_REGISTERS:
        return path.name != "native_test.cpp"
    if path.is_relative_to(RUNTIME) or path.is_relative_to(TARGET):
        return True
    if (
        path.is_relative_to(ABI)
        or path.is_relative_to(CORE)
        or path.is_relative_to(DRIVERS)
        or path.is_relative_to(PACKAGES)
        or path.is_relative_to(SDK)
    ):
        return False
    rel = path.relative_to(ROOT)
    return path.is_relative_to(SOFTAP_FIXTURE) or (
        rel.parts[0] in ("components", "main")
        and "tests" not in rel.parts
        and "test" not in path.stem
    )


def compilation_database(folder):
    path = folder / "compile_commands.json"
    if not path.is_file():
        raise RuntimeError(
            f"missing {path}; generate the compilation databases as described in quality.md"
        )
    entries = {}
    for row in json.loads(path.read_text(encoding="utf8")):
        cwd = Path(row["directory"])
        file = (cwd / row["file"]).resolve()
        args = row["arguments"] if "arguments" in row else shlex.split(row["command"])
        entries[file] = (cwd, args)
    return entries


def compile_flags(cwd, args, source):
    flags = []
    skip = False
    for arg in args[1:]:
        if skip:
            skip = False
        elif arg in ("-o", "-MT", "-MF", "-MQ"):
            skip = True
        elif arg not in ("-c", "-MD", "-MMD") and (
            arg.startswith("-") or (cwd / arg).resolve() != source
        ):
            flags.append(arg)
    return flags


def hardware_command(path, database):
    source = ROOT / "components/robot_io/robot_io.cpp" if path.parent == NECK_REGISTERS else path
    if path == AVATAR / "main/main.cpp":
        source = ROOT / "main/stackchan_mod.cpp"
    if path == ROOT / "tests/sd_card/probe.cpp" and path not in database:
        source = TARGET / "stackchan_sd_card.cpp"
    if (path.is_relative_to(RUNTIME) or path.is_relative_to(TARGET)) and path.suffix in HEADERS:
        source = path.with_suffix(".cpp")
        if source not in database and not source.exists():
            main_source = ROOT / "main" / (path.stem + ".cpp")
            if main_source in database:
                source = main_source
            else:
                peers = sorted(
                    (p for p in database if p.parent == path.parent and p.suffix == ".cpp"),
                    key=lambda p: ("-I" + str(ROOT / "main") not in database[p][1], str(p)),
                )
                if not peers and path.is_relative_to(RUNTIME):
                    peers = sorted(
                        p
                        for p in database
                        if (
                            p.is_relative_to(RUNTIME)
                            or p == ROOT / "components/usb_audio/usb_audio.cpp"
                        )
                        and p.suffix == ".cpp"
                    )
                if peers:
                    source = peers[0]
    if source not in database:
        if path.is_relative_to(RUNTIME) or path.is_relative_to(TARGET):
            raise RuntimeError(
                f"{source} has no ESP-IDF compile command; reconfigure the host build"
            )
        rel = path.relative_to(ROOT)
        group = (
            ROOT.joinpath(*rel.parts[:2]) if rel.parts[0] == "components" else ROOT / rel.parts[0]
        )
        choices = [p for p in database if p.is_relative_to(group)]
        if path.suffix in HEADERS and not choices:
            # Header-only IDF components have no row. Use the real command of a consumer
            # that has this component's include directory in its search path.
            include_arg = "-I" + str(group / "include")
            choices = [
                unit
                for unit, (_, flags) in database.items()
                if unit.is_relative_to(ROOT / "main") and include_arg in flags
            ]
        elif path.suffix not in HEADERS:
            choices = []
        if not choices:
            raise RuntimeError(
                f"{rel} has no ESP-IDF compile command. Enable the relevant component or pass its --build-dir."
            )
        # Analyze headers in the same component's compilation environment.
        source = min(choices, key=lambda p: (p.stem != path.stem, p.suffix == ".c", str(p)))
    cwd, args = database[source]
    if "clang" not in Path(args[0]).name:
        raise RuntimeError("ESP-IDF compile database must use IDF_TOOLCHAIN=clang")
    flags = compile_flags(cwd, args, source)
    if path == AVATAR / "main/main.cpp":
        flags.insert(0, "-I" + str(AVATAR / "main/vendor"))
    if path.suffix in HEADERS:
        flags += ["-x", "c" if source.suffix == ".c" and path.suffix == ".h" else "c++"]
    return cwd, flags


@cache
def native_target():
    result = invoke(["cc", "-dumpmachine"])
    if result.returncode:
        raise RuntimeError("native tests require a host C compiler")
    return result.stdout.strip()


def host_target_flags():
    flags = ["--target=" + native_target()]
    if sys.platform.startswith("linux"):
        flags.append("--gcc-toolchain=/usr")
    return flags


def portable_command(path):
    rel = path.relative_to(ROOT if path.is_relative_to(ROOT) else FIRMWARE)
    guest = is_guest(path)
    c = path.suffix == ".c"
    scene_builder = path in (
        SDK / "core/include/stackchan/scene.hpp",
        SDK / "tests/scene.cpp",
        PACKAGES / "probes/scene_tap/mod.cpp",
        ROOT / "tests/installed_mod/scene_mod.cpp",
    )
    standard = "c11" if c else "c++20" if scene_builder else "c++17"
    flags = [f"-std={standard}", "-x", "c" if c else "c++"]
    if guest:
        # Check the freestanding guest ABI including the opt-in C++20 SDK.
        flags += [
            "--target=wasm32",
            "-mcpu=mvp",
            "-ffreestanding",
            "-fno-builtin",
            "-I" + str(CORE / "include"),
            "-I" + str(ABI / "include"),
            "-I" + str(SDK / "core/include"),
            "-I" + str(SDK / "providers/include"),
            '-DSTACKCHAN_PCM_ORIGIN="https://fixture.invalid"',
            '-DSTACKCHAN_MEDIA_URL="https://fixture.invalid/media"',
        ]
        if not c:
            flags += ["-fno-rtti", "-fno-exceptions"]
    else:
        flags += host_target_flags()
        if path.is_relative_to(AVATAR):
            flags += [
                "-I" + str(AVATAR / "main/vendor"),
                "-DSHAPOGFX_FORMAT_RGB565=1",
                "-DSHAPOGFX2D_LVGL_FONT=0",
                "-DSHAPOGFX2D_TEXT_EFFECT=0",
            ]
        paths = [
            ROOT / "main",
            RUNTIME,
            TARGET,
            ROOT / "tests/installed_mod/ports",
            ROOT / "tests/stubs/esp_idf",
            ROOT / ".wasm3/source",
            ROOT / ".dr_libs",
            FIRMWARE / "vendor/stackchan-voice/include",
        ]
        components = sorted((ROOT / "components").glob("*/include"))
        if rel.parts[:2] == ("tests", "http_server"):
            paths.insert(0, ROOT / "tests/http_server/ports")
        shared = [CORE / "include", CORE, ABI / "include"]
        sdk = [SDK / "core/include", SDK / "providers/include"]
        include_sdk = (
            path.is_relative_to(SDK) or path.is_relative_to(PACKAGES) or "tests" in rel.parts
        )
        if path.is_relative_to(SDK):
            paths += shared + sdk + components
        else:
            paths += components + shared + (sdk if include_sdk else [])
        flags += ["-I" + str(p) for p in paths]
    return ROOT, flags


def tidy_cpp(path, spans, tidy, database, native):
    if path.is_relative_to(ABI):
        cwd, flags = (
            path.parent,
            [
                "-std=c11",
                "-x",
                "c",
                *host_target_flags(),
                "-I" + str(ABI / "include"),
            ],
        )
    elif path.is_relative_to(CORE) or path.is_relative_to(DRIVERS):
        language, standard = ("c", "c11") if path.suffix in {".c", ".h"} else ("c++", "c++17")
        cwd, flags = (
            path.parent,
            [
                "-std=" + standard,
                "-x",
                language,
                *host_target_flags(),
                "-I" + str(CORE / "include"),
                "-I" + str(ABI / "include"),
            ],
        )
        if path.is_relative_to(CORE_AVDS):
            flags.append("-I" + str(CORE_AVDS))
    elif is_hardware(path):
        cwd, flags = hardware_command(path, database)
    elif path.is_relative_to(PODCAST_TESTS / "artwork_fixture"):
        consumer = PODCAST_TESTS / "artwork_service.cpp"
        if consumer not in native:
            raise RuntimeError(
                "missing artwork-service target; configure the Podcast tests as in quality.md"
            )
        cwd, args = native[consumer]
        flags = compile_flags(cwd, args, consumer) + host_target_flags()
    elif path in native and not is_guest(path):
        cwd, args = native[path]
        flags = compile_flags(cwd, args, path) + host_target_flags()
    elif (
        (
            (
                path.is_relative_to(ROOT)
                and path.relative_to(ROOT).parts[:2] == ("tests", "installed_mod")
            )
            or path.is_relative_to(PODCAST_TESTS)
        )
        and path.suffix not in HEADERS
        and not is_guest(path)
    ):
        raise RuntimeError(
            f"{path.name} is missing from the native test build; reconfigure as in quality.md"
        )
    else:
        cwd, flags = portable_command(path)
    selected = {"name": str(path)}
    if spans:
        selected["lines"] = spans
    command = [
        tidy,
        "--quiet",
        "--config-file=" + str(ROOT / ".clang-tidy"),
        "--line-filter=" + json.dumps([selected]),
        str(path),
        "--",
        *flags,
    ]
    with tempfile.TemporaryDirectory() as folder:
        # Mirror the generated guest configuration without using device credentials.
        voice = PACKAGES / "examples/voice_path_check"
        if path == voice / "websocket/mod.cpp":
            generate = runpy.run_path(str(voice / "websocket_settings.py"))["websocket_settings"]
            settings = Path(folder) / "settings.hpp"
            settings.write_text(generate({"specifier": "openAIRealtime", "apiKey": "fixture"}))
            command.extend(["-include", str(settings)])
        if path.suffix in HEADERS:
            wrapper = Path(folder) / "header.cpp"
            includes = [path]
            sdk_mod = SDK / "core/include/stackchan/mod.hpp"
            if (
                path.is_relative_to(SDK / "core/include/stackchan")
                or path.is_relative_to(SDK / "providers/include/stackchan")
            ) and sdk_mod.is_file():
                includes.insert(0, sdk_mod)
            wrapper.write_text(
                "".join("#include " + json.dumps(p.as_posix()) + "\n" for p in includes),
                encoding="utf8",
            )
            command[command.index(str(path))] = str(wrapper)
        result = invoke(command, cwd=cwd)
    return [result.stdout] if result.returncode else []


def verify_config():
    tidy = require("clang-tidy", ESP_LLVM)
    formatter = require("clang-format", ESP_LLVM)
    ruff = require("ruff", RUFF)
    commands = [
        [tidy, "--verify-config", "--config-file=" + str(ROOT / ".clang-tidy")],
        [formatter, "--dump-config", "--style=file:" + str(ROOT / ".clang-format")],
        [
            ruff,
            "check",
            "--config",
            str(ROOT / "ruff.toml"),
            "--show-settings",
            str(Path(__file__)),
        ],
    ]
    for command in commands:
        result = invoke(command)
        if result.returncode:
            raise RuntimeError(result.stdout)
    print(f"Validated Espressif LLVM {ESP_LLVM} and Ruff {RUFF} configuration.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check-config",
        action="store_true",
        help="validate all three tool configurations and versions",
    )
    group = parser.add_mutually_exclusive_group()
    group.add_argument(
        "--base", default="HEAD", help="base commit for staged, unstaged and untracked changes"
    )
    group.add_argument("--all", action="store_true", help="audit all project-owned sources")
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=ROOT / "build/quality",
        help="ESP-IDF Clang build directory",
    )
    parser.add_argument(
        "--fix-format", action="store_true", help="apply formatter changes to the selected lines"
    )
    parser.add_argument(
        "--only", choices=("format", "tidy", "python"), help="run one family of checks"
    )
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("jobs must be positive")
    if args.check_config:
        verify_config()
        return 0
    if args.fix_format:
        if args.only and args.only != "format":
            parser.error("--fix-format only runs the formatters")
        args.only = "format"
    selected = selection(args.base, args.all)
    cpp = {p: s for p, s in selected.items() if p.suffix in CPP}
    python = {p: s for p, s in selected.items() if p.suffix == ".py"}
    diagnostics = []
    if python and args.only in (None, "python", "format"):
        ruff = require("ruff", RUFF)
        for path, spans in python.items():
            diagnostics += check_python(
                path, spans, ruff, args.fix_format, lint=args.only != "format"
            )
    if cpp and args.only in (None, "format"):
        formatter = require("clang-format", ESP_LLVM)
        for path, spans in cpp.items():
            diagnostics += format_cpp(path, spans, formatter, args.fix_format)
    if cpp and args.only in (None, "tidy"):
        tidy = require("clang-tidy", ESP_LLVM)
        database = (
            compilation_database(args.build_dir.resolve()) if any(map(is_hardware, cpp)) else {}
        )
        if any(p.is_relative_to(SOFTAP_FIXTURE) for p in cpp):
            database.update(compilation_database(args.build_dir.resolve() / "softap"))
        needs_native = any(
            path.suffix not in HEADERS
            and not path.is_relative_to(ABI)
            and not path.is_relative_to(CORE)
            and not is_guest(path)
            and not is_hardware(path)
            for path in cpp
        )
        native = (
            compilation_database(args.build_dir.resolve() / "native")
            if needs_native and (ROOT / "tests/installed_mod/CMakeLists.txt").exists()
            else {}
        )
        if any(path.is_relative_to(PODCAST_TESTS) for path in cpp):
            podcast = compilation_database(args.build_dir.resolve() / "podcast")
            native.update(
                {path: row for path, row in podcast.items() if path.is_relative_to(PODCAST_TESTS)}
            )
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for output in pool.map(
                lambda item: tidy_cpp(*item, tidy, database, native), cpp.items()
            ):
                diagnostics += output
    print(f"Selected {len(cpp)} C/C++ and {len(python)} Python files.")
    for message in diagnostics:
        print(message.rstrip(), file=sys.stderr)
    return int(bool(diagnostics))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
