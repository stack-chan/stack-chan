"""Install one voice path test image, run a local check, and restore six flash regions."""

import argparse
import importlib.util
import os
import subprocess
import sys
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests"), str(ROOT / "tests/mimic_pair_hil")]


def run(a):
    import firmware
    import mod
    from live_webrtc_hil import checked_snapshot
    from transport import Rom

    if not {
        'CONFIG_STACKCHAN_SERVO_DRIVER="none"',
        "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y",
    }.issubset(a.sdkconfig.read_text().splitlines()):
        raise ValueError("Expected the servo-none touch-console build")
    if not a.test:
        raise ValueError("An exercise command is required")
    spec = importlib.util.spec_from_file_location("preserve", ROOT / "tests/mimic_pair_hil/run.py")
    preserve = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(preserve)
    folder = a.baseline or Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / (
        "path-" + uuid.uuid4().hex
    )
    folder.parent.mkdir(parents=True, exist_ok=True)
    bundle = {"host.bin": a.host.read_bytes(), "trial.scmod": a.package.read_bytes()}
    with firmware.device_lock(a.port), Rom(a.port) as dev:
        dev.host_hint = a.original_host
        dev.dictionary_hint = ROOT.parent / "firmware/vendor/stackchan-voice/data/stackchan-ja.aqd"
        try:
            record = (
                checked_snapshot(folder, dev, a, preserve, firmware, mod)
                if a.baseline
                else preserve.snapshot(
                    dev, folder, a.table.read_bytes(), a.original_mod, firmware, mod
                )
            )
        except BaseException:
            dev.detach()
            mod.boot_selection(a.port)
            raise
        try:
            print("Installing fixture host and trial MOD", flush=True)
            preserve.install(dev, record, bundle, "trial", firmware, mod)
            dev.detach()
            if tuple(mod.boot_selection(a.port) or ()) != tuple(record["trial"]):
                raise RuntimeError("The test MOD did not reach ready")
            print("Trial MOD ready", flush=True)
            subprocess.run([sys.executable, *a.test, "--port", a.port], check=True)
        finally:
            print("Restoring and checking six flash regions", flush=True)
            preserve.restore(dev, folder, firmware, mod)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True)
    p.add_argument("--baseline", type=Path)
    for name in ("original-host", "original-mod", "table", "sdkconfig", "host", "package"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("test", nargs=argparse.REMAINDER)
    args = p.parse_args()
    if args.test[:1] == ["--"]:
        args.test.pop(0)
    run(args)
