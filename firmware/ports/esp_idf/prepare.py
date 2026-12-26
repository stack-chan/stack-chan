"""Fetch pinned board support and the C++ MOD interpreter."""

import os
import subprocess
from pathlib import Path

BASE = Path(__file__).resolve().parent / ".upstream"
URL = "https://github.com/ciniml/stackchan-idf.git"
REVISION = "34ad86d375646e47e25594df9b9308fdca0512dc"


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
    webrtc = BASE.parent / ".webrtc"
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
            BASE.parent / ".shapo-gfx",
            "https://github.com/shapoco/shapo-gfx.git",
            (BASE.parent / "shapo-gfx.rev").read_text().strip(),
        )
    checkout(
        BASE.parent / "LovyanHAL",
        "https://github.com/lovyan03/LovyanHAL.git",
        "1991959ad58d0d6f9873b172175873d53ba5d1c0",
    )
    wasm3 = BASE.parent / ".wasm3"
    checkout(
        wasm3, "https://github.com/wasm3/wasm3.git", "28ecb9af6d2040e474a70f7cb7f43666740141fb"
    )
    apply_patch(wasm3, BASE.parent / "components/mod_loader/wasm3-dispatch.patch")
    checkout(
        BASE.parent / ".dr_libs",
        "https://github.com/mackron/dr_libs.git",
        "dfbebc36e7a17a0f9511798c1bd77d96f0e74413",
    )
    checkout(BASE, URL, REVISION)
    git(BASE, "submodule", "update", "--init", "--depth=1", check=True)
    unified = BASE / "components/M5Unified"
    patches = (
        BASE / "patches/m5unified.patch",
        BASE.parent / "components/voice/m5unified-mic-timeout.patch",
        BASE.parent / "components/voice/m5unified-mic-capture.patch",
        BASE.parent / "components/voice/m5unified-speaker-meter.patch",
        BASE.parent / "components/voice/m5unified-duplex-codecs.patch",
    )
    for patch in patches:
        apply_patch(unified, patch)


if __name__ == "__main__":
    prepare()
