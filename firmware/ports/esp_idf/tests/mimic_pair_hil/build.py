"""Build the test-only image in a separate copy of a checkout containing both mimic MODs."""

import argparse
import hashlib
import json
import os
import secrets
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source", type=Path, required=True, help="Checkout root with the mDNS patch applied"
    )
    parser.add_argument("--work", type=Path, required=True, help="Empty private build directory")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    src, work, out = (p.resolve() for p in (args.source, args.work, args.out))
    if src in work.parents or work == src or (work.exists() and any(work.iterdir())):
        raise SystemExit("Use a new build directory outside the checkout")
    clone = work / "src"
    clone.mkdir(parents=True)
    for name in (
        "firmware/abi",
        "firmware/core",
        "firmware/drivers",
        "firmware/runtime",
        "firmware/sdk",
        "firmware/packages",
        "firmware/vendor/stackchan-voice",
        "firmware/ports/esp_idf",
    ):
        shutil.copytree(
            src / name,
            clone / name,
            symlinks=True,
            ignore=shutil.ignore_patterns(
                ".git",
                "build",
                "build-*",
                "dist",
                "__pycache__",
                "managed_components",
                ".upstream",
                ".wasm3",
                ".dr_libs",
                "sdkconfig",
                "sdkconfig.old",
            ),
        )
    root = clone / "firmware/ports/esp_idf"
    for name in ("managed_components", ".upstream", ".wasm3", ".dr_libs"):
        (root / name).symlink_to(
            (src / "firmware/ports/esp_idf" / name).resolve(), target_is_directory=True
        )
    subprocess.run(["git", "apply", "--check", HERE / "fixture.patch"], cwd=clone, check=True)
    subprocess.run(["git", "apply", HERE / "fixture.patch"], cwd=clone, check=True)
    key = root / "tests/mimic_pair/session_key.hpp"
    shutil.copyfile(HERE / "measure.inc", key.parent / "measure.inc")
    key.write_text(
        '#pragma once\nnamespace mimic_hil { constexpr char ssid[] = "sc-hil-'
        + secrets.token_hex(5)
        + '"; constexpr char passphrase[] = "'
        + secrets.token_hex(16)
        + '"; }\n'
    )
    config = work / "sdkconfig"
    config.write_text(
        'CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y\nCONFIG_STACKCHAN_TEST_NECK_TRACE=y\nCONFIG_STACKCHAN_WIFI_SSID=""\n'
        "# CONFIG_ESP_WIFI_NVS_ENABLED is not set\n# CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE is not set\n"
    )
    build = work / "build"
    subprocess.run(
        [
            "idf.py",
            "-B",
            build,
            "-D",
            f"SDKCONFIG={config}",
            "-D",
            "IDF_TARGET=esp32s3",
            "reconfigure",
        ],
        cwd=root,
        check=True,
    )
    for line in config.read_text().splitlines():
        if (
            line.startswith(("CONFIG_STACKCHAN_WIFI_SSID=", "CONFIG_STACKCHAN_WIFI_PASSWORD="))
            and line.split("=", 1)[1] != '""'
        ):
            raise SystemExit("Expected a credential-free image")
    subprocess.run(
        ["cmake", "--build", build, "--target", "app", "--parallel", "8"], cwd=root, check=True
    )
    out.mkdir(parents=True, exist_ok=True)
    for filename, local in (
        ("host.bin", "stack-chan-host.bin"),
        ("partition-table.bin", "partition_table/partition-table.bin"),
    ):
        shutil.copyfile(build / local, out / filename)
    for role in ("main", "follow"):
        subprocess.run(
            [
                sys.executable,
                root / "tools/mod.py",
                "build",
                root.parents[1] / f"packages/examples/mimic_{role}/mod.cpp",
                "-o",
                out / f"{role}.scmod",
            ],
            check=True,
        )
    files = ("host.bin", "partition-table.bin", "main.scmod", "follow.scmod")
    (out / "manifest.json").write_text(
        json.dumps({n: hashlib.sha256((out / n).read_bytes()).hexdigest() for n in files}, indent=2)
    )
    os.chmod(key, 0o600)


if __name__ == "__main__":
    main()
