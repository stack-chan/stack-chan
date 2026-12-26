"""Exercise default MOD Wi-Fi settings with an isolated WPA test AP, restoring NVS in memory.

Build the temporary ESP32-S3 application from the ESP-IDF 5.5 environment:
    idf.py -C firmware/ports/esp_idf/tests/fixtures/wifi_softap -B /tmp/sc-wifi-ap -DIDF_TARGET=esp32s3 build
Run the test from the repository with pyserial and esptool 5 installed:
    python firmware/ports/esp_idf/tests/hil/settings_wifi_cores3.py --port COM12 --ap-port COM6 --ap-image /tmp/sc-wifi-ap/stackchan_wifi_fixture.bin
"""

import argparse
import secrets
import sys
import time
from contextlib import contextmanager
from pathlib import Path

import esptool
import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import firmware


def tap(c, x, y):
    c.send(f"tap {x} {y}")
    c.wait(rf"ui-touch: release x={x} y={y}")


def enter(c):
    HardReset(c.port, uses_usb=True)()
    c.wait("mod-boot: ready slot=", 45)
    c.pixel(170, 205, 0x2125)
    tap(c, 238, 206)
    c.pixel(318, 82, 0x2125)
    tap(c, 160, 62)
    result = c.wait(r"ui-wifi: state=\d+ count=0 online=(\d)")
    time.sleep(0.45)
    return bool(int(result[1]))


def scan(c):
    tap(c, 65, 96)
    m = c.wait(r"ui-wifi: state=2 count=(\d+) online=(\d)", 20)
    n = int(m[1])
    c.connected_on_scan = bool(int(m[2]))
    time.sleep(0.4)
    return n


def choose(c, index, count):
    if not 0 <= index < count:
        raise RuntimeError("Fixture row absent in the current scan")
    for _ in range(count):
        c.send("wftst 1 0")
        state = c.wait(r"ui-wifi-fixture: visible=(-?\d+) password=(\d)")
        if int(state[2]):
            raise RuntimeError(
                "Expected the access point list, but its password keyboard is still visible"
            )
        visible = int(state[1])
        if 126 <= visible < 240:
            tap(c, 160, visible)
            time.sleep(1.15)
            c.send("wftst 1 0")
            c.wait("ui-wifi-fixture: visible=-1 password=1")
            return
        c.send("down 140 215")
        time.sleep(0.08)
        c.send("move 140 173")
        time.sleep(0.08)
        c.send("up 140 173")
        time.sleep(0.35)
    raise RuntimeError("Fixture not present on the rendered access point list")


def submit(c, secret):
    # The lab fixture uses lowercase letters in the first QWERTY row.
    keys = "qwertyuiop"
    for ch in secret:
        x = 20 + 31 * keys.index(ch)
        for _ in range(2):
            c.send(f"tap {x} 98")
            time.sleep(0.55)
    tap(c, 298, 20)


def fixture_row(c, ap):
    c.send("wftst 1 0")
    result = c.wait(r"ui-wifi-fixture: guard=1 row=(-?\d+) ap=([0-9a-f]{8}) client=([0-9a-f]{8})")
    index = int(result[1])
    if index < 0:
        raise RuntimeError("Isolated WPA fixture missing; no connection attempted")
    if ap.identifier != result[2]:
        raise RuntimeError("Rendered test network does not match the dedicated radio")
    return index, result[3]


def wait_page(c, page):
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        c.send("wftst 1 0")
        status = c.wait(r"ui-wifi-fixture: visible=(-?\d+) password=(\d) list=(\d) offline=(\d)")
        if page == "list" and int(status[3]) and int(status[1]) >= 0:
            return
        if page == "offline" and int(status[4]):
            return
        time.sleep(0.15)
    raise RuntimeError(f"Expected {page} after touch, last Wi-Fi view: {status[0]}")


def run(c, ap, secret):
    enter(c)
    tap(c, 65, 96)
    c.wait(r"ui-wifi: state=1 count=\d+ online=\d", 10)
    tap(c, 65, 96)
    c.wait(r"ui-wifi: state=(?:0|4) count=\d+ online=\d", 10)
    n = scan(c)
    if ap is None:
        tap(c, 20, 20)
        c.pixel(318, 82, 0x2125)
        print(f"Scanned {n} distinct access points and returned to Settings.")
        return
    index, client = fixture_row(c, ap)
    choose(c, index, n)
    wrong = ("w" if secret[0] == "q" else "q") + secret[1:]
    submit(c, wrong)
    c.wait(r"ui-wifi: state=5", 35)
    ap.wait(rf"qa-ap rejected client={client}", 20)
    wait_page(c, "list")
    tap(c, 235, 96)
    wait_page(c, "offline")
    tap(c, 78, 191)
    wait_page(c, "list")
    index, _ = fixture_row(c, ap)
    choose(c, index, n)
    submit(c, secret)
    c.wait(r"ui-wifi: state=4 count=\d+ online=1", 35)
    ap.wait(rf"qa-ap lease client={client}", 20)
    enter(c)
    n = scan(c)
    if not c.connected_on_scan:
        c.wait(r"ui-wifi: state=2 count=\d+ online=1", 25)
    index, rebooted = fixture_row(c, ap)
    assert rebooted == client
    ap.wait(rf"qa-ap joined client={client}", 20)
    choose(c, index, n)
    submit(c, wrong)
    c.wait(r"ui-wifi: state=5", 35)
    ap.wait(rf"qa-ap rejected client={client}", 20)
    wait_page(c, "list")
    tap(c, 235, 96)
    wait_page(c, "offline")
    tap(c, 239, 191)
    c.wait(r"ui-lcd: presented screen=0", 8)
    assert not enter(c)
    print(
        "Isolated AP verified failed auth, matching client lease and reconnect after reboot. "
        "Offline cancellation and confirmed clear passed."
    )


def snapshot(port, saved=None):
    with esptool.detect_chip(port) as rom:
        dev = rom.run_stub()
        try:
            table = firmware.partitions(dev.read_flash(firmware.TABLE, firmware.SECTOR))
            part = table["nvs"]
            assert part.type == 1 and part.subtype == 2
            current = dev.read_flash(part.offset, part.size)
            if saved is not None and current != saved:
                esptool.write_flash(dev, [(part.offset, saved)])
                if dev.read_flash(part.offset, part.size) != saved:
                    raise RuntimeError("Original NVS restoration did not verify")
            return current
        finally:
            dev.hard_reset()


@contextmanager
def serial_console(port):
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as stream:
        stream.port = port
        stream.dtr = stream.rts = False
        stream.open()
        yield Console(stream)


@contextmanager
def fixture(port, image_path, key):
    image = image_path.read_bytes()
    if len(image) < 4096 or image[0] != 0xE9 or image[12:14] != bytes((9, 0)):
        raise ValueError("Expected the ESP32-S3 lab fixture app image")
    with esptool.detect_chip(port) as rom:
        dev = rom.run_stub()
        table = firmware.partitions(dev.read_flash(firmware.TABLE, firmware.SECTOR))
        apps = [entry for entry in table.values() if entry.type == 0]
        if len(apps) != 1 or apps[0].subtype != 0 or len(image) > apps[0].size:
            raise ValueError("Fixture requires exactly one factory application with enough space")
        offset = apps[0].offset
        length = (len(image) + firmware.SECTOR - 1) // firmware.SECTOR * firmware.SECTOR
        backup = dev.read_flash(offset, length)
    try:
        with esptool.detect_chip(port) as rom:
            dev = rom.run_stub()
            esptool.write_flash(dev, [(offset, image)])
            if dev.read_flash(offset, len(image)) != image:
                raise RuntimeError("Temporary access point image did not verify")
            dev.hard_reset()
        with serial_console(port) as ap:
            HardReset(ap.port, uses_usb=True)()
            ap.wait("qa-ap ready", 20)
            ap.send("key " + key)
            ap.identifier = ap.wait(r"qa-ap serving ap=([0-9a-f]{8})", 15)[1]
            yield ap
    finally:
        with esptool.detect_chip(port) as rom:
            dev = rom.run_stub()
            esptool.write_flash(dev, [(offset, backup)])
            if dev.read_flash(offset, length) != backup:
                raise RuntimeError("Original factory application failed verification")
            dev.hard_reset()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True)
    p.add_argument(
        "--ap-port", help="second CoreS3, dedicated to the isolated 4-minute WPA2 fixture"
    )
    p.add_argument("--ap-image", type=Path, help="stackchan_wifi_fixture.bin")
    args = p.parse_args()
    if (
        bool(args.ap_port) != bool(args.ap_image)
        or args.port.lower() == (args.ap_port or "").lower()
    ):
        p.error("Supply both --ap-port and --ap-image, with different device ports")
    with firmware.device_lock(args.port):
        if not args.ap_port:
            with serial_console(args.port) as c:
                run(c, None, None)
            return
        if not hasattr(esptool, "write_flash"):
            p.error("Two-board tests require esptool 5 with its in-memory flash API")
        secret = "".join(secrets.choice("qwertyuiop") for _ in range(16))
        before = snapshot(args.port)
        try:
            with (
                firmware.device_lock(args.ap_port),
                fixture(args.ap_port, args.ap_image, secret) as ap,
            ):
                with serial_console(args.port) as c:
                    run(c, ap, secret)
        finally:
            snapshot(args.port, before)


if __name__ == "__main__":
    main()
