"""Verify STK and Nordic UART pose reception with a Windows BLE central and a USB CoreS3."""

import argparse
import asyncio
import json
import os
import re
import struct
import sys
import time
import uuid
from pathlib import Path

import serial
from bleak import BleakClient, BleakScanner

root = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(root / "tools"), str(root / "tests/mimic_pair_hil")]

service = "tech.stackchan.demos.mediapipe"
uart = "6e40000{}-b5a3-f393-e0a9-e50e24dcca9e"
stk = "450f932b-bb09-4fe3-9856-6f66ddcc43ec"
write = "a2abc192-26aa-45d9-aa17-42db27585c57"
virtual = bytes.fromhex("021122334455")
everyone = b"\xff" * 6


def record(kind, data):
    return b"SLB1" + bytes((1, kind, 0, 0)) + virtual + everyone + bytes((0, len(data))) + data


def tracking(index):
    body = json.dumps(
        dict(
            service=service,
            type="tracking.update",
            payload=[4, 7, 0, 0, 1, 32, -32, 2, 7, -129, 64, 128, 255],
        ),
        separators=(",", ":"),
    ).encode()
    h = 2166136261
    for c in service.encode():
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    frame = struct.pack(">4sBBIBBIH", b"SLP1", 3, 2, index, 0, 1, h, len(body)) + body
    return record(2, frame)


def proof(port, goal, mouth=None):
    deadline = time.monotonic() + 1.8
    while time.monotonic() < deadline:
        port.write(b"proof 0 0\n")
        window = time.monotonic() + 0.22
        while time.monotonic() < window:
            line = port.readline()
            m = re.search(rb"ui-proof: .*?emotion=(\d+) .*?mouth=([-.\d]+)", line)
            if m and int(m[1]) == goal and (mouth is None or abs(float(m[2]) - mouth) < 0.1):
                return True
    return False


def hand_pixel(port):
    port.write(b"watch 236 45\n")
    end = time.monotonic() + 1
    while time.monotonic() < end:
        match = re.search(rb"ui-pixel: presented x=236 y=45 rgb565=([0-9a-f]{4})", port.readline())
        if match:
            return int(match[1], 16)
    raise RuntimeError("No LCD sample at the peace sprite")


async def cheer(client, port):
    await client.write_gatt_char(
        write, b'{"yaw":0,"pitch":0,"emotion":"neutral","hooray":false}', response=True
    )
    if not await asyncio.to_thread(proof, port, 0):
        raise RuntimeError("The release of the previous cheer was not received")
    await client.write_gatt_char(
        write, b'{"yaw":0,"pitch":0,"emotion":"HaPpY","hooray":true}', response=True
    )
    if not await asyncio.to_thread(proof, port, 3):
        raise RuntimeError("Happy state missing")
    deadline = time.monotonic() + 14
    while time.monotonic() < deadline:
        line = await asyncio.to_thread(port.readline)
        report = re.search(rb"submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)", line)
        if report:
            values = tuple(map(int, report.groups()))
            print("cheer submitted/output/peak/underruns", *values, flush=True)
            if min(values[:3]) <= 0 or values[3]:
                raise RuntimeError("Cheer output was silent or interrupted")
            return
    raise RuntimeError("Missing audio playback report")


async def exercise(role, mac, source, port):
    svc = stk if role == "cheerup_ble" else uart.format(1)
    addr = mac.hex(":").upper()
    device = await BleakScanner.find_device_by_filter(
        lambda d, a: d.address.upper() == addr and svc in a.service_uuids, timeout=24
    )
    if device is None:
        raise RuntimeError("Target with matching COM identity and service did not advertise")
    p = serial.Serial(port=None, baudrate=115200, timeout=0.12)
    p.dtr = p.rts = False
    p.port = port
    with p:
        async with BleakClient(device, timeout=20, winrt={"use_cached_services": False}) as c:
            if not c.services.get_service(svc):
                raise RuntimeError("Required GATT service absent")
            if role == "cheerup_ble":
                for _ in range(3):
                    await cheer(c, p)
            else:
                hello = bytearray()

                async def notified(_, data):
                    hello.extend(data)

                await c.start_notify(uart.format(3), notified)
                for _ in range(60):
                    if len(hello) >= 22:
                        break
                    await asyncio.sleep(0.05)
                if hello[:8] != b"SLB1\x01\x01\0\0" or hello[8:14] != source:
                    raise RuntimeError("Subscription HELLO mismatch")

                async def send(data):
                    for offset in range(0, len(data), 20):
                        await c.write_gatt_char(
                            uart.format(2), data[offset : offset + 20], response=True
                        )

                await send(record(1, b""))
                background = await asyncio.to_thread(hand_pixel, p)
                await send(tracking(201))
                if not await asyncio.to_thread(proof, p, 3, 1):
                    raise RuntimeError("Tracking face and mouth missing")
                sprite = await asyncio.to_thread(hand_pixel, p)
                if sprite == background:
                    raise RuntimeError("No peace sprite at the tracked position")
                await asyncio.sleep(1.25)
                if not await asyncio.to_thread(proof, p, 0, 0):
                    raise RuntimeError("Stale tracking failed to clear")
                if await asyncio.to_thread(hand_pixel, p) != background:
                    raise RuntimeError("Timed-out hand remained on screen")
                print(
                    "NUS HELLO and tracking, happy and mouth=1, timeout neutral and mouth=0, "
                    f"LCD hand pixel {background:04x}/{sprite:04x}/{background:04x}",
                    flush=True,
                )


def main():
    import firmware
    import mod
    import run as preserve

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--host", type=Path, required=True)
    parser.add_argument("--sdkconfig", type=Path, required=True)
    parser.add_argument("--table", type=Path, required=True)
    parser.add_argument("--original-host", type=Path)
    parser.add_argument("--original-mod", type=Path, required=True)
    parser.add_argument("--original-slot", choices=("mod_a", "mod_b"), required=True)
    parser.add_argument("--original-generation", type=int, required=True)
    parser.add_argument("--cheerup", type=Path, required=True)
    parser.add_argument("--mediapipe", type=Path, required=True)
    args = parser.parse_args()
    config = set(args.sdkconfig.read_text(encoding="utf8").splitlines())
    required = {
        "CONFIG_BT_NIMBLE_ENABLED=y",
        "CONFIG_ESP32S3_UNIVERSAL_MAC_ADDRESSES_FOUR=y",
        "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y",
        "CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y",
        'CONFIG_STACKCHAN_SERVO_DRIVER="none"',
    }
    if not required.issubset(config):
        raise RuntimeError(
            "The diagnostic build needs servo none, BLE, console, playback trace, and four MAC addresses"
        )
    bundle = {
        "host.bin": args.host.read_bytes(),
        "cheerup_ble.scmod": args.cheerup.read_bytes(),
        "mediapipe_ble.scmod": args.mediapipe.read_bytes(),
    }
    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("nus-" + uuid.uuid4().hex)
    folder.parent.mkdir(parents=True, exist_ok=True)
    with firmware.device_lock(args.port), preserve.Rom(args.port) as d:
        d.host_hint = args.original_host
        d.dictionary_hint = root.parent / "firmware/vendor/stackchan-voice/data/stackchan-ja.aqd"
        try:
            r = preserve.snapshot(
                d, folder, args.table.read_bytes(), args.original_mod, firmware, mod
            )
            if tuple(r["active"]) != (args.original_slot, args.original_generation):
                raise RuntimeError("Unexpected original boot selection")
        except BaseException:
            d.detach()
            mod.boot_selection(args.port)
            raise
        print("DPAPI backup", folder, flush=True)
        base = bytes.fromhex(r["chip"])
        bt = base[:-1] + bytes([(base[-1] + 2) & 255])
        try:
            for i, role in enumerate(("cheerup_ble", "mediapipe_ble")):
                if i == 0:
                    preserve.install(d, r, bundle, role, firmware, mod)
                else:
                    slot, gen = r["trial"]
                    p = preserve.layout(d, r, firmware)[slot]
                    pkg = mod.package(mod.unpack(bundle[role + ".scmod"])[0], gen)
                    d.write_many([(p.offset, pkg)])
                d.detach()
                if tuple(mod.boot_selection(args.port) or ()) != tuple(r["trial"]):
                    raise RuntimeError("Trial MOD failed to start: " + role)
                asyncio.run(exercise(role, bt, base, args.port))
        finally:
            preserve.restore(d, folder, firmware, mod)


if __name__ == "__main__":
    main()
