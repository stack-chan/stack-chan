"""Install one known SD fixture from the ordinary startup screen and restore the board."""

import argparse
import json
import os
import sys
import uuid
from contextlib import contextmanager
from pathlib import Path

import serial
from esptool.reset import HardReset

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
sys.path.insert(0, str(HERE.parent / "mimic_pair_hil"))
sys.path.insert(0, str(HERE.parent / "hil"))

NAME = "PortCheck20261201.scmod"


@contextmanager
def boot(port, slot, generation):
    from drawer_screen_cores3 import Console

    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = port
        uart.dtr = uart.rts = False
        uart.open()
        uart.reset_input_buffer()
        HardReset(uart, uses_usb=True)()
        console = Console(uart)
        console.wait(rf"mod-boot: ready slot={slot} generation={generation}\b", 40)
        yield console


def tap(console, x, y):
    console.send(f"tap {x} {y}")
    console.wait(rf"ui-touch: release x={x} y={y}")


def fixture_command(console, mode, success):
    console.send("sdtrial status")
    console.wait(rf"sd-trial: mode={mode} status=ready\b")
    console.send(f"sdtrial {mode} {NAME}")
    outcome = rf"sd-trial: mode={mode} status=(?!working\b)(\w+)"
    try:
        state = console.wait(outcome, 15)[1]
    except TimeoutError:
        console.send("sdtrial status")
        state = console.wait(outcome, 15)[1]
    if state != success:
        raise RuntimeError(f"SD {mode} returned {state}")


def exercise(args, console, next_slot, generation):
    console.stable(lambda crc: crc == args.splash_crc, 1600)
    tap(console, 82, 206)
    console.stable(lambda crc: crc == args.list_crc, 2500)
    tap(console, 120, 70)
    console.stable(lambda crc: crc == args.confirm_crc, 2000)
    tap(console, 82, 206)
    console.stable(lambda crc: crc == args.list_crc, 2000)
    tap(console, 120, 70)
    console.stable(lambda crc: crc == args.confirm_crc, 2000)
    console.send("tap 238 206")
    console.wait(rf"mod-boot: ready slot={next_slot} generation={generation}\b", 45)
    console.pixel(90, 212, 0xFFFF)
    tap(console, 125, 115)
    console.pixel(31, 174, 0)
    console.pixel(30, 178, 0xFFFF)
    tap(console, 125, 115)
    console.pixel(31, 174, 0xFFFF)
    console.pixel(30, 178, 0)


def check_nvs(before, after):
    from mod_update_cores3 import wifi_settings
    from nvs_parser import NVS_Partition

    def records(raw):
        entries = [
            entry
            for page in NVS_Partition("nvs", bytearray(raw)).pages
            for entry in page.entries
            if entry.state == "Written"
        ]
        spaces = {entry.raw[24]: entry.key for entry in entries if entry.raw[0] == 0}
        result = []
        for entry in entries:
            namespace = spaces[entry.raw[0]] if entry.raw[0] else ""
            if (namespace, entry.key) == ("phy", "cal_data"):
                continue
            result.append(bytes(entry.raw) + b"".join(child.raw for child in entry.children))
        return sorted(result)

    if wifi_settings(before) != wifi_settings(after) or records(before) != records(after):
        raise AssertionError("Unexpected live NVS change outside PHY calibration")


def run(args):
    import firmware
    import mod
    import run as preserve
    from transport import Rom, dpapi

    sys.path.insert(0, str(args.nvs_parser_dir))
    import nvs_parser  # noqa: F401

    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("sd-install-" + uuid.uuid4().hex)
    previous = args.previous
    standard = args.standard.read_bytes()
    expected, file_generation = mod.unpack(args.fixture.read_bytes())
    if file_generation != 0:
        raise ValueError("Expected a portable generation-zero fixture")
    mod.unpack(standard)
    images = {mode: getattr(args, mode).read_bytes() for mode in ("seed", "ordinary", "cleanup")}
    if len({preserve.digest(image) for image in images.values()}) != 3:
        raise ValueError("Expected three distinct hosts")
    print("Recovery directory:", folder, flush=True)
    with firmware.device_lock(args.port), Rom(args.port) as dev:
        old = json.loads((previous / "record.json").read_text())
        try:
            parts = preserve.layout(dev, old, firmware)
            for name in preserve.REGIONS:
                dev.hints[parts[name].offset] = dpapi(
                    (previous / (name + ".dpapi")).read_bytes(), False
                )
            dev.detach()
            record = preserve.snapshot(dev, folder, args.table.read_bytes(), None, firmware, mod)
        except BaseException:
            dev.detach()
            mod.boot_selection(args.port)
            raise

        def host(mode):
            image = images[mode]
            if image[:1] != b"\xe9" or len(image) > parts["factory"].size:
                raise ValueError("Invalid host image")
            dev.write_many([(parts["factory"].offset, image)])
            dev.detach()

        trial_slot, trial_gen = record["trial"]
        target_slot = record["active"][0]
        created = False
        try:
            preserve.install(
                dev,
                record,
                {"host.bin": images["seed"], "setup.scmod": standard},
                "setup",
                firmware,
                mod,
            )
            dev.detach()
            with boot(args.port, trial_slot, trial_gen) as console:
                fixture_command(console, "seed", "created")
                created = True
                preserve.save(
                    folder / "sd-created.json",
                    json.dumps(
                        {
                            "file": NAME,
                            "sha256": preserve.digest(args.fixture.read_bytes()),
                            "chip": record["chip"],
                        }
                    ).encode(),
                )
            host("ordinary")
            with boot(args.port, trial_slot, trial_gen) as console:
                exercise(args, console, target_slot, trial_gen + 1)
            wanted = mod.package(expected, trial_gen + 1)
            if dev.read(parts[target_slot].offset, len(wanted)) != wanted:
                raise AssertionError("Selected MOD does not match the verified SD fixture")
            print(
                f"Confirmed selection and cancellation, then booted {target_slot} generation {trial_gen + 1}",
                flush=True,
            )
        finally:
            try:
                if created:
                    host("cleanup")
                    active = mod.boot_selection(args.port)
                    if not active:
                        raise RuntimeError("Cannot boot the cleanup host")
                    with boot(args.port, *active) as console:
                        fixture_command(console, "cleanup", "removed")
                    preserve.save(folder / "sd-removed", b"verified\n")
                    print("Removed the verified fixture", flush=True)
            finally:
                try:
                    nvs = parts["nvs"]
                    check_nvs(
                        dpapi((folder / "nvs.dpapi").read_bytes(), False),
                        dev.read(nvs.offset, nvs.size),
                    )
                finally:
                    preserve.restore(dev, folder, firmware, mod, settings_changed=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    for key in ("previous", "standard", "fixture", "seed", "ordinary", "cleanup", "table"):
        cli.add_argument("--" + key, required=True, type=Path)
    cli.add_argument(
        "--nvs-parser-dir",
        required=True,
        type=Path,
        help="ESP-IDF components/nvs_flash/nvs_partition_tool",
    )
    for key in ("splash-crc", "list-crc", "confirm-crc"):
        cli.add_argument("--" + key, required=True, type=lambda value: int(value, 16))
    run(cli.parse_args())
