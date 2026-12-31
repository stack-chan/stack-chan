"""Fetch pinned board support and the C++ MOD interpreter."""

import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent
LOVYAN_HAL_REV = "e6b269931f2cfbf023dfa334a0091d2921c95225"
_LEGACY_LOVYAN_HAL_REV = "1991959ad58d0d6f9873b172175873d53ba5d1c0"
_LEGACY_PATCHED_BLOBS = {
    "src/lhal/v2/boards/m5stack/esp32s3/cores3.hpp": "a368c68bda0576cc7e8bf2ee15ce34e6de1071f6",
    "impl/lhal/v2/variants/frameworks/espidf/hal/spi/spi.inl": "eb71b5434d618c5b05dec19a83686adc2012a387",
}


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


def restore_legacy_lovyan_hal(directory):
    if not (directory / ".git").is_dir():
        return
    head = git(directory, "rev-parse", "HEAD", capture_output=True, text=True)
    if head.returncode or head.stdout.strip() != _LEGACY_LOVYAN_HAL_REV:
        return
    status = git(directory, "status", "--porcelain", "--untracked-files=normal", check=True,
                 capture_output=True, text=True).stdout.splitlines()
    restore = []
    for line in status:
        path = line[3:]
        if not line.startswith(" M ") or path not in _LEGACY_PATCHED_BLOBS:
            raise SystemExit(f"LovyanHAL has local changes; preserve them before running prepare.py: {directory}")
        blob = git(directory, "hash-object", "--", path, check=True, capture_output=True, text=True)
        if blob.stdout.strip() != _LEGACY_PATCHED_BLOBS[path]:
            raise SystemExit(f"LovyanHAL has local changes; preserve them before running prepare.py: {directory}")
        restore.append(path)
    # Only remove byte-for-byte generated patches; never discard a developer's changes.
    if restore:
        git(directory, "restore", "--", *restore, check=True)


def require_clean_lovyan_hal(directory):
    if not (directory / ".git").is_dir():
        return
    status = git(directory, "status", "--porcelain", "--untracked-files=normal", check=True,
                 capture_output=True, text=True)
    if status.stdout.strip():
        raise SystemExit(f"LovyanHAL has local changes; preserve them before running prepare.py: {directory}")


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
    restore_legacy_lovyan_hal(lovyan_hal)
    require_clean_lovyan_hal(lovyan_hal)
    checkout(lovyan_hal, "https://github.com/lovyan03/LovyanHAL.git", LOVYAN_HAL_REV)
    require_clean_lovyan_hal(lovyan_hal)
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
