"""Back up two CoreS3s, test both beacon directions, then verify both restorations."""

import argparse
import json
import sys
from contextlib import ExitStack
from pathlib import Path

from beacon_pair_cores3 import pair


def trial(args):
    tests = Path(__file__).resolve().parents[1]
    sys.path[:0] = [str(tests / "mimic_pair_hil"), str(tests.parent / "tools")]
    import firmware
    import mod
    import run as preserve
    from transport import Rom, dpapi

    if args.first.casefold() == args.second.casefold():
        raise ValueError("Choose two different devices")
    backups = [args.backup / name for name in ("first", "second")]
    if args.backup.resolve().is_relative_to(tests.parents[1]):
        raise ValueError("Keep the recovery folder outside the checkout")
    with ExitStack() as stack:
        for port in sorted((args.first, args.second)):
            stack.enter_context(firmware.device_lock(port))
        devices = [stack.enter_context(Rom(port)) for port in (args.first, args.second)]
        if args.restore:
            preserve.recover(devices, backups, firmware, mod)
            return
        config = set((args.bundle / "sdkconfig").read_text().splitlines())
        if (
            not {
                'CONFIG_STACKCHAN_SERVO_DRIVER="none"',
                "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y",
                "CONFIG_BT_NIMBLE_ENABLED=y",
            }
            <= config
        ):
            raise ValueError("Expected a NimBLE test host with touch console and disabled servos")
        images = {
            name: (args.bundle / name).read_bytes()
            for name in ("host.bin", "beacon_advertiser.scmod", "beacon_scanner.scmod")
        }
        table = (args.bundle / "partition-table.bin").read_bytes()
        args.backup.mkdir(mode=0o700, parents=True, exist_ok=False)
        inspected = []
        records = []
        try:
            for dev, folder, hint in zip(
                devices, backups, (args.first_hint, args.second_hint), strict=True
            ):
                inspected.append(dev)
                dev.host_hint = args.first_host if dev is devices[0] else args.second_host
                if hint:
                    parts = preserve.layout(
                        dev, json.loads((hint / "record.json").read_text()), firmware
                    )
                    for name in preserve.REGIONS:
                        dev.hints[parts[name].offset] = dpapi(
                            (hint / (name + ".dpapi")).read_bytes(), False
                        )
                    dev.detach()
                records.append(preserve.snapshot(dev, folder, table, None, firmware, mod))
            if records[0]["chip"] == records[1]["chip"]:
                raise ValueError("The two ports identify the same chip")
        finally:
            for dev in inspected:
                dev.detach()
                mod.boot_selection(dev.port)
        try:
            faults = []
            for sender, receiver in ((0, 1), (1, 0)):
                for index, role in ((sender, "beacon_advertiser"), (receiver, "beacon_scanner")):
                    dev, record = devices[index], records[index]
                    preserve.install(dev, record, images, role, firmware, mod)
                    dev.detach()
                    if tuple(mod.boot_selection(dev.port) or ()) != tuple(record["trial"]):
                        raise RuntimeError(f"{dev.port} did not boot its {role} MOD")
                faults.extend(pair(devices[sender].port, devices[receiver].port, check_audio=True))
            if faults:
                raise AssertionError(f"Greeting playback faults: {faults}")
        finally:
            preserve.recover(devices, backups, firmware, mod)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--first", required=True, help="Advertiser for the first pass")
    parser.add_argument("--second", required=True)
    parser.add_argument("--backup", type=Path, required=True)
    parser.add_argument("--bundle", type=Path)
    parser.add_argument("--first-hint", type=Path)
    parser.add_argument("--second-hint", type=Path)
    parser.add_argument("--first-host", type=Path, help="Current host as a flash-read hint")
    parser.add_argument("--second-host", type=Path, help="Current host as a flash-read hint")
    parser.add_argument("--restore", action="store_true")
    arguments = parser.parse_args()
    if not arguments.restore and not arguments.bundle:
        parser.error("Supply --bundle for a new trial")
    trial(arguments)
