"""Exercise the original Web settings protocol against the CoreS3 volume slider."""

import argparse
import asyncio
import json
import os
import re
import sys
import time
import uuid as unique_id
from pathlib import Path

import serial
from bleak import BleakClient, BleakScanner
from drawer_screen_cores3 import Console
from esptool.reset import HardReset
from settings_touch_geometry_cores3 import PRESSED, SURFACE, knob


def uuid(index):
    return f"6e40000{index}-b5a3-f393-e0a9-e50e24dcca9e"


def volume_screen(console):
    console.port.reset_input_buffer()
    HardReset(console.port, uses_usb=True)()
    console.wait(r"mod-boot: ready slot=", 45)
    console.pixel(170, 205, SURFACE)
    console.send("tap 238 206")
    console.wait(r"ui-touch: release x=238 y=206")
    console.pixel(318, 82, SURFACE)
    console.pixel(318, 83, PRESSED)
    console.send("tap 160 106")
    return int(console.wait(r"ui-slider: mounted value=(\d+)")[1])


async def run(console, address):
    initial = await asyncio.to_thread(volume_screen, console)
    device = await BleakScanner.find_device_by_filter(
        lambda d, a: d.address.upper() == address and uuid(1) in a.service_uuids, timeout=25
    )
    if device is None:
        raise RuntimeError("The USB target did not advertise the preference service")
    target = 38 if initial != 38 else 57
    prefix = b'{"_batch":{"tts.volume":'
    tail = f'"{target / 100}"}}}}'.encode()
    async with BleakClient(device, winrt={"use_cached_services": False}) as first:
        await first.write_gatt_char(uuid(2), prefix, response=True)
    async with BleakClient(device, winrt={"use_cached_services": False}) as client:
        echoed = asyncio.Event()

        def notification(_, data):
            doc = json.loads(data)
            if doc.get("prop") == "tts.volume" and doc.get("value") == str(target / 100):
                echoed.set()

        await client.start_notify(uuid(3), notification)
        await client.write_gatt_char(uuid(2), tail, response=True)
        await asyncio.sleep(3.2)
        await asyncio.to_thread(knob, console.pixel, initial)
        await client.write_gatt_char(uuid(2), prefix, response=True)
        await client.write_gatt_char(uuid(2), tail, response=True)
        await asyncio.wait_for(echoed.wait(), 8)
        await asyncio.to_thread(knob, console.pixel, target)
    actual = await asyncio.to_thread(volume_screen, console)
    if actual != target:
        raise AssertionError(f"After reboot expected {target}%, got {actual}%")
    print(f"BLE stale fragment discarded, batch acknowledged, LCD and reboot retained {target}%")


def exercise(port, record):
    base = bytes.fromhex(record["chip"])
    address = (base[:-1] + bytes([(base[-1] + 2) & 255])).hex(":").upper()
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.dtr = uart.rts = False
        uart.port = port
        uart.open()
        try:
            asyncio.run(run(Console(uart), address))
        except RuntimeError:
            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                line = uart.readline().decode(errors="replace").strip()
                if re.search(r"^Backtrace:|^PC\s*:|^Core\s+\d+ register dump", line):
                    print(line, flush=True)
            raise


def trial(args):
    root = Path(__file__).resolve().parents[1]
    sys.path[:0] = [str(root / "tools"), str(root / "tests/mimic_pair_hil")]
    import firmware
    import mod
    import run as preserve
    from transport import Rom, dpapi

    config = set(args.sdkconfig.read_text().splitlines())
    if not {'CONFIG_STACKCHAN_SERVO_DRIVER="none"', "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y",
            "CONFIG_BT_NIMBLE_ENABLED=y"} <= config:
        raise ValueError("Expected a CoreS3 BLE and touch-console image with servo disabled")
    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("pref-" + unique_id.uuid4().hex)
    bundle = {"host.bin": args.host.read_bytes(), "settings.scmod": args.package.read_bytes()}
    with firmware.device_lock(args.port), Rom(args.port) as dev:
        try:
            if args.previous:
                old = json.loads((args.previous / "record.json").read_text())
                parts = preserve.layout(dev, old, firmware)
                for name in preserve.REGIONS:
                    dev.hints[parts[name].offset] = dpapi((args.previous / (name + ".dpapi")).read_bytes(), False)
                dev.detach()
            record = preserve.snapshot(dev, folder, args.table.read_bytes(), None, firmware, mod)
        except BaseException:
            dev.detach()
            mod.boot_selection(args.port)
            raise
        try:
            preserve.install(dev, record, bundle, "settings", firmware, mod)
            dev.detach()
            if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                raise RuntimeError("Settings MOD did not reach ready")
            exercise(args.port, record)
        finally:
            preserve.restore(dev, folder, firmware, mod, settings_changed=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    for key in ("sdkconfig", "table", "host", "package"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--previous", type=Path, help="Same-board backup to accelerate verified USB reads")
    trial(parser.parse_args())
