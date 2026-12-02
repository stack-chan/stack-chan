"""Run both conversation hosts on one COM12 and restore its original flash before releasing it."""

import argparse
import http.client
import json
import os
import ssl
import subprocess
import sys
import time
import uuid
from contextlib import contextmanager
from pathlib import Path

import serial
from esptool.reset import HardReset

FIRMWARE = Path(__file__).resolve().parents[4]
ROOT = FIRMWARE / "ports/esp_idf"
sys.path[:0] = [
    str(ROOT / path)
    for path in (
        "tools",
        "tests/hil",
        "tests/mimic_pair_hil",
        "tests/startup_wifi",
        "../../packages/probes/lan_dialogue",
    )
]


def provision(dev, record, image, profile):
    import firmware
    import run as preserve
    from drawer_screen_cores3 import Console

    region = preserve.layout(dev, record, firmware)["factory"]
    content = image.read_bytes()
    if content[:1] != b"\xe9" or len(content) > region.size:
        raise ValueError("Invalid provisioning app")
    dev.write_many([(region.offset, content)])
    dev.detach()
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = dev.port
        uart.dtr = uart.rts = False
        uart.open()
        HardReset(uart, uses_usb=True)()
        console = Console(uart)
        console.wait("dialogue-trial: awaiting USB profile", 45)
        uart.write(profile)
        console.wait("dialogue-trial: profile saved", 10)


@contextmanager
def gateway(args, address, evidence):
    command = [
        sys.executable,
        str(FIRMWARE / "packages/probes/lan_dialogue/windows_provider.py"),
        "--bind",
        address,
        "--port",
        str(args.https_port),
        "--tls",
        str(args.tls),
        "--render-fixture",
        str(args.fixture),
        "--evidence-dir",
        str(evidence),
    ]
    with (
        (evidence.parent / (evidence.name + ".log")).open("x") as log,
        subprocess.Popen(
            command, stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW
        ) as process,
    ):
        try:
            ctx = ssl.create_default_context(cafile=str(args.ca))
            for _ in range(20):
                if process.poll() is not None:
                    raise RuntimeError(f"Gateway stopped; see {log.name}")
                conn = http.client.HTTPSConnection(address, args.https_port, context=ctx, timeout=2)
                try:
                    conn.request("GET", "/health")
                    reply = conn.getresponse()
                    if reply.status == 200 and reply.read() == b"ready":
                        break
                except ConnectionRefusedError:
                    time.sleep(0.25)
                finally:
                    conn.close()
            else:
                raise TimeoutError("The conversation gateway did not reach ready")
            yield
        finally:
            if process.poll() is None:
                process.terminate()
            process.wait()


def trial(args):
    import firmware
    import mod
    import run as preserve
    from main_heap_cores3 import trial as measure_heap
    from render_fixture import Fixture, compare_runs, run_locked
    from temporary_hotspot import hotspot_ipv4, temporary_hotspot
    from transport import Rom, dpapi

    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("dialogue-" + uuid.uuid4().hex)
    fixture = Fixture(args.fixture)
    if not fixture.manifest.get("watermark"):
        raise ValueError("Use the watermarked acoustic fixture")
    guest = args.package.read_bytes()
    payload, _ = mod.unpack(guest)
    drawer, _ = mod.unpack(args.drawer_package.read_bytes())
    if f"https://{args.address}:{args.https_port}".encode() not in payload:
        raise ValueError("The conversation MOD uses a different gateway")
    if args.before.read_bytes() == args.after.read_bytes():
        raise ValueError("Provide distinct baseline and candidate hosts")
    args.output.mkdir(parents=True, exist_ok=False)
    with firmware.device_lock(args.port), Rom(args.port) as dev:
        try:
            if args.previous:
                old = json.loads((args.previous / "record.json").read_text())
                parts = preserve.layout(dev, old, firmware)
                for name in preserve.REGIONS:
                    dev.hints[parts[name].offset] = dpapi(
                        (args.previous / (name + ".dpapi")).read_bytes(), False
                    )
                dev.detach()
            record = preserve.snapshot(dev, folder, args.table.read_bytes(), None, firmware, mod)
            print(f"Verified recovery snapshot at {folder}", flush=True)
        except BaseException:
            dev.detach()
            mod.boot_selection(args.port)
            raise
        try:
            with temporary_hotspot() as profile:
                if hotspot_ipv4() != args.address:
                    raise RuntimeError("Hotspot address differs from the certified gateway")
                profile[0] = 4  # Both hosts must read the same explicit 10% gain.
                provision(dev, record, args.provision, profile)
                for label, host in (("before", args.before), ("after", args.after)):
                    evidence = args.output / (label + "-events")
                    with gateway(args, args.address, evidence):
                        preserve.install(
                            dev,
                            record,
                            {"host.bin": host.read_bytes(), "dialogue.scmod": guest},
                            "dialogue",
                            firmware,
                            mod,
                        )
                        dev.detach()
                        if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                            raise RuntimeError(f"{label} host did not start the conversation MOD")
                        run_locked(
                            argparse.Namespace(
                                directory=args.fixture,
                                port=args.port,
                                evidence=evidence,
                                host_image=host,
                                mod=args.package,
                                output=args.output / (label + ".json"),
                                label=label,
                                turns=3,
                                attempts=4,
                                recognition_timeout=15,
                                timeout=90,
                            )
                        )
                    slot, generation = record["trial"]
                    region = preserve.layout(dev, record, firmware)[slot]
                    drawer_image = mod.package(drawer, generation)
                    if len(drawer_image) > region.size:
                        raise ValueError("Drawer package exceeds its trial slot")
                    dev.write_many([(region.offset, drawer_image)])
                    dev.detach()
                    if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                        raise RuntimeError(f"{label} host did not start the Drawer MOD")
                    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as uart:
                        uart.dtr = uart.rts = False
                        uart.port = args.port
                        uart.open()
                        rows = measure_heap(uart, 30)
                    (args.output / (label + "-heap.json")).write_text(json.dumps(rows, indent=2))
                    print(f"{label} internal RAM: {rows}", flush=True)
        finally:
            preserve.restore(dev, folder, firmware, mod, settings_changed=True)
    compare_runs(
        argparse.Namespace(first=args.output / "before.json", second=args.output / "after.json")
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in (
        "before",
        "after",
        "table",
        "package",
        "drawer-package",
        "provision",
        "tls",
        "ca",
        "fixture",
        "output",
    ):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--previous", type=Path)
    parser.add_argument("--port", required=True)
    parser.add_argument("--address", required=True)
    parser.add_argument("--https-port", type=int, default=8443)
    trial(parser.parse_args())
