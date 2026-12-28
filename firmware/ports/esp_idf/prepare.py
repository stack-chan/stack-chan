"""Fetch pinned board support and the C++ MOD interpreter."""

import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def git(directory, *args, **kwargs):
    return subprocess.run(["git", "-C", directory, *args], **kwargs)


def checkout(directory, url, revision):
    directory.mkdir(exist_ok=True)
    if not (directory / ".git").is_dir():
        if any(directory.iterdir()):
            raise SystemExit(f"Expected an empty dependency directory at {directory}")
        git(directory, "init", check=True)
    if git(directory, "cat-file", "-e", revision, stderr=subprocess.DEVNULL).returncode:
        git(directory, "fetch", "--depth=1", url, revision, check=True)
    git(directory, "checkout", "--detach", revision, check=True)


def apply_patch(directory, patch):
    if git(directory, "apply", "--reverse", "--check", patch, stderr=subprocess.DEVNULL).returncode:
        git(directory, "apply", patch, check=True)


def prepare():
    webrtc = ROOT / ".webrtc"
    revision = "c8650846b512e6e1375e5f78c1c41619b8d645eb"
    webrtc.mkdir(exist_ok=True)
    if not (webrtc / ".git").is_dir():
        if any(webrtc.iterdir()):
            raise SystemExit(f"Expected an empty dependency directory at {webrtc}")
        git(webrtc, "init", check=True)
        git(webrtc, "sparse-checkout", "init", "--cone", check=True)
        git(webrtc, "sparse-checkout", "set", "components/esp_peer", check=True)
        git(
            webrtc,
            "remote",
            "add",
            "origin",
            "https://github.com/espressif/esp-webrtc-solution.git",
            check=True,
        )
    if git(webrtc, "cat-file", "-e", revision, stderr=subprocess.DEVNULL).returncode:
        git(webrtc, "fetch", "--filter=blob:none", "--depth=1", "origin", revision, check=True)
    git(webrtc, "checkout", "--detach", revision, check=True)
    if not os.environ.get("STACKCHAN_SHAPOGFX_SOURCE"):
        checkout(
            ROOT / ".shapo-gfx",
            "https://github.com/shapoco/shapo-gfx.git",
            (ROOT / "shapo-gfx.rev").read_text().strip(),
        )
    lovyan_hal = ROOT / "LovyanHAL"
    checkout(
        lovyan_hal,
        "https://github.com/lovyan03/LovyanHAL.git",
        "1991959ad58d0d6f9873b172175873d53ba5d1c0",
    )
    apply_patch(lovyan_hal, ROOT / "components/board/cores3-shared-buses.patch")
    # ESP-IDF 6.1 rejects the one-bit SPI settling transfer on ESP32-S3.
    apply_patch(lovyan_hal, ROOT / "components/board/cores3-spi-settle.patch")
    wasm3 = ROOT / ".wasm3"
    checkout(
        wasm3, "https://github.com/wasm3/wasm3.git", "28ecb9af6d2040e474a70f7cb7f43666740141fb"
    )
    apply_patch(wasm3, ROOT / "components/mod_loader/wasm3-dispatch.patch")
    checkout(
        ROOT / ".dr_libs",
        "https://github.com/mackron/dr_libs.git",
        "dfbebc36e7a17a0f9511798c1bd77d96f0e74413",
    )
    checkout(
        ROOT / ".expected",
        "https://github.com/TartanLlama/expected.git",
        "1770e3559f2f6ea4a5fb4f577ad22aeb30fbd8e4",
    )


if __name__ == "__main__":
    prepare()
