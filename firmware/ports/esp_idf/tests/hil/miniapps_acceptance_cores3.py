"""Run four ordinary MiniApps with one CoreS3 diagnostic host, then restore all six flash regions."""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import uuid
from contextlib import nullcontext
from pathlib import Path
from urllib.parse import urlsplit

HIL = Path(__file__).resolve().parent
TESTS = HIL.parent
ROOT = TESTS.parent
APPS = ("podcast", "playground", "hello", "catch")


def prepare(folder, address):
    from podcast_radio_cores3 import prepare as media_prepare

    media_prepare(folder, f"http://{address}:8517", None)
    for name, package in (
        ("playground", "mini_app_ui_sample"),
        ("hello", "hello_balloon"),
        ("catch", "stackchan_catch"),
    ):
        subprocess.run(
            [
                sys.executable,
                ROOT / "tools/mod.py",
                "build",
                ROOT.parents[1] / "packages/examples" / package / "mod.cpp",
                "-o",
                folder / f"{name}.scmod",
            ],
            check=True,
        )
    for color in ("red", "blue"):
        subprocess.run(
            [
                "ffmpeg",
                "-loglevel",
                "error",
                "-y",
                "-f",
                "lavfi",
                "-i",
                f"color=c={color}:s=320x160",
                "-frames:v",
                "1",
                "-threads",
                "1",
                folder / f"{color}.jpg",
            ],
            check=True,
        )


def exercise(name, port, folder, origin):
    def run(script, *arguments):
        subprocess.run([sys.executable, "-u", HIL / script, "--port", port, *arguments], check=True)

    if name == "podcast":
        endpoint = ["--bind", origin.hostname, "--http-port", str(origin.port)]
        run(
            "podcast_artwork_cores3.py",
            "--standalone",
            *endpoint,
            "--red-jpeg",
            folder / "red.jpg",
            "--blue-jpeg",
            folder / "blue.jpg",
        )
        run("podcast_radio_cores3.py", "podcast", *endpoint, "--output", folder)
    else:
        run(
            {
                "playground": "ui_playground_cores3.py",
                "hello": "hello_balloon_cores3.py",
                "catch": "catch_cores3.py",
            }[name]
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    actions = p.add_subparsers(dest="action", required=True)
    generate = actions.add_parser("prepare")
    generate.add_argument("folder", type=Path)
    generate.add_argument("--address", default="192.168.137.1")
    run = actions.add_parser("run")
    run.add_argument("folder", type=Path)
    run.add_argument("--build", required=True, type=Path, help="ESP-IDF build directory")
    run.add_argument(
        "--previous",
        required=True,
        type=Path,
        help="Earlier verified DPAPI snapshot of the same device",
    )
    run.add_argument(
        "--provision",
        type=Path,
        help="Use a temporary Windows hotspot and this USB provisioning firmware",
    )
    recover = actions.add_parser("restore")
    recover.add_argument("snapshot", type=Path)
    for action in (run, recover):
        action.add_argument("--port", required=True)
    args = p.parse_args()
    if args.action == "prepare":
        prepare(args.folder, args.address)
        return

    sys.path[:0] = [
        str(ROOT / "tools"),
        str(HIL),
        str(TESTS / "mimic_pair_hil"),
        str(TESTS / "startup_wifi"),
        str(ROOT.parents[1] / "packages/probes/lan_dialogue/tests"),
    ]
    import firmware
    import mod
    import run as preserve
    from transport import Rom, dpapi

    if args.action == "restore":
        with firmware.device_lock(args.port), Rom(args.port) as dev:
            preserve.restore(dev, args.snapshot, firmware, mod, settings_changed=True)
        return

    origin = urlsplit((args.folder / "origin.txt").read_text().strip())
    if origin.scheme != "http" or not origin.hostname or not origin.port:
        raise ValueError("Expected a local fixture origin with a port")
    for file in ("red.jpg", "blue.jpg", "tone.mp3", "tone.samples"):
        if not (args.folder / file).stat().st_size:
            raise ValueError(f"Empty fixture {file}")
    packages = {name: (args.folder / f"{name}.scmod").read_bytes() for name in APPS}
    for name, payload in packages.items():
        if mod.unpack(payload)[1]:
            raise ValueError(f"Expected a generation-zero package for {name}")
    description = json.loads((args.build / "project_description.json").read_text())
    host = (args.build / description["app_bin"]).read_bytes()
    config = (args.build / "config/sdkconfig.json").read_text()
    sdk = json.loads(config)
    if sdk.get("STACKCHAN_SERVO_DRIVER") != "none" or not sdk.get("STACKCHAN_TEST_TOUCH_CONSOLE"):
        raise ValueError("This test requires a servo-none touch-console host")
    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("miniapps-" + uuid.uuid4().hex)
    print(f"Host {hashlib.sha256(host).hexdigest()}, recovery snapshot {folder}", flush=True)
    hotspot = nullcontext()
    if args.provision:
        from hotspot_benchmark import provision
        from temporary_hotspot import hotspot_ipv4, temporary_hotspot

        if not args.provision.is_file():
            raise FileNotFoundError(args.provision)
        hotspot = temporary_hotspot()

    with firmware.device_lock(args.port), Rom(args.port) as dev:
        try:
            prior = json.loads((args.previous / "record.json").read_text())
            parts = preserve.layout(dev, prior, firmware)
            for name in preserve.REGIONS:
                dev.hints[parts[name].offset] = dpapi(
                    (args.previous / (name + ".dpapi")).read_bytes(), False
                )
            dev.detach()
            record = preserve.snapshot(
                dev,
                folder,
                (args.build / "partition_table/partition-table.bin").read_bytes(),
                None,
                firmware,
                mod,
            )
        except BaseException:
            dev.detach()
            mod.boot_selection(args.port)
            raise
        changed = False
        try:
            if list(record["active"]) != ["mod_b", 47]:
                raise RuntimeError("Expected the original conversation in mod_b generation 47")
            slot, gen = record["trial"]
            with hotspot as profile:
                if args.provision:
                    if str(hotspot_ipv4()) != origin.hostname:
                        raise ValueError(
                            "The compiled Podcast origin must be the temporary hotspot address"
                        )
                    changed = True
                    provision(dev, record, args.provision, profile)
                for index, (name, payload) in enumerate(packages.items()):
                    if index:
                        dev.write_many(
                            [(parts[slot].offset, mod.package(mod.unpack(payload)[0], gen))]
                        )
                    else:
                        preserve.install(
                            dev,
                            record,
                            {"host.bin": host, name + ".scmod": payload},
                            name,
                            firmware,
                            mod,
                        )
                    dev.detach()
                    if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                        raise RuntimeError(f"{name} failed to start")
                    print(
                        name, "selected", slot, gen, hashlib.sha256(payload).hexdigest(), flush=True
                    )
                    exercise(name, args.port, args.folder, origin)
        finally:
            preserve.restore(dev, folder, firmware, mod, settings_changed=changed)


if __name__ == "__main__":
    main()
