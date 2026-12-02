"""Check the standard MOD's translated Drawer row, callback, and face-tap behavior."""

import argparse
import json
import os
import sys
import time
import uuid
from contextlib import contextmanager
from pathlib import Path

import serial
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "ports/esp_idf/tests/hil"))
from drawer_screen_cores3 import Console

# installed_mod_test --localized-drawer renders this region using the ordinary MOD.
CRC = {"ja": "dfd1e127", "en": "fc3c540d", "zh-CN": "9ea7197e"}


def check(console, locale, slot, generation):
    console.port.reset_input_buffer()
    HardReset(console.port, uses_usb=True)()
    console.wait(rf"mod-boot: ready slot={slot} generation={generation}\b", 45)
    for _ in range(2):
        console.send("tap 120 150")
        console.wait(r"ui-touch: release x=120 y=150")
        console.send("tap 300 22")
        console.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            console.send("panel 0 0")
            frame = console.wait(
                r"ui-panel: crc=(\w+) pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+)"
            )
            if frame[3] == "160":
                if frame.groups() != (CRC[locale], "38400", "160", "-1", "1"):
                    raise AssertionError(frame[0])
                break
        else:
            raise TimeoutError("The opened drawer was not presented")
        console.send("tap 230 22")
        console.wait(r"ui-lcd: presented screen=0 bar=1 drawer=0")
    print(
        f"{locale} translated row {CRC[locale]} retained after face taps; both selections closed the Drawer"
    )


@contextmanager
def console_for(port):
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as device:
        device.port = port
        device.dtr = device.rts = False
        device.open()
        yield Console(device)


def trial(args):
    root = Path(__file__).resolve().parents[3] / "ports/esp_idf"
    sys.path[:0] = [str(root / "tools"), str(root / "tests/mimic_pair_hil")]
    import firmware
    import mod
    import run as preserve
    from settings_language_cores3 import choose, enter
    from transport import Rom, dpapi

    required = {'CONFIG_STACKCHAN_SERVO_DRIVER="none"', "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y"}
    if not required <= set(args.sdkconfig.read_text().splitlines()):
        raise ValueError("Expected a touch-console host with servo disabled")
    backup = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("localized-" + uuid.uuid4().hex)
    host = args.host.read_bytes()
    settings = args.settings.read_bytes()
    guest = args.package.read_bytes()
    mod.unpack(settings)
    mod.unpack(guest)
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
            record = preserve.snapshot(dev, backup, args.table.read_bytes(), None, firmware, mod)
        except BaseException:
            dev.detach()
            mod.boot_selection(args.port)
            raise
        try:
            preserve.install(
                dev,
                record,
                {"host.bin": host, "settings.scmod": settings},
                "settings",
                firmware,
                mod,
            )
            parts = preserve.layout(dev, record, firmware)
            slot, generation = record["trial"]

            def select(package):
                blob = mod.package(mod.unpack(package)[0], generation)
                if len(blob) > parts[slot].size:
                    raise ValueError("MOD exceeds the trial slot")
                dev.write_many([(parts[slot].offset, blob)])
                dev.detach()

            for index, locale in enumerate(CRC):
                if index:
                    select(settings)
                dev.detach()
                with console_for(args.port) as console:
                    enter(console)
                    choose(console, index)
                select(guest)
                with console_for(args.port) as console:
                    check(console, locale, slot, generation)
        finally:
            preserve.restore(dev, backup, firmware, mod, settings_changed=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    for key in ("sdkconfig", "table", "host", "settings", "package"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--previous", type=Path)
    trial(parser.parse_args())
