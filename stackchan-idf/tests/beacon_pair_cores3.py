"""Exercise two preinstalled beacon MODs through CoreS3 touch consoles."""

import argparse
import contextlib
import re
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def wait_ready(console, role):
    try:
        console.wait(r"mod-boot: ready slot=", 45)
    except TimeoutError as error:
        raise TimeoutError(
            f"{console.port.port} {role}: no MOD ready notification in 45s"
        ) from error


def open_console(stack, name, role):
    port = serial.Serial(port=None, baudrate=115200, timeout=0.2)
    port.port = name
    port.dtr = port.rts = False
    port.open()
    stack.callback(port.close)
    HardReset(port, uses_usb=True)()
    console = Console(port)
    wait_ready(console, role)
    return console


def observe(console, action, major, command, check_audio):
    packet = rf"beacon: {action} major=(?P<major>\d+) minor=(?P<minor>\d+)"
    pattern = packet
    if check_audio:
        pattern += (
            r"|ui-audio: gain=\d+ volume=\d+ submitted=(?P<samples>\d+) "
            r"output=(?P<output>\d+) underruns=(?P<underruns>\d+) discarded=(?P<discarded>\d+)"
            r"|(?:beacon-audio: (?:start|alloc)|i2s_common:|i2s_std:).*"
        )
    deadline = time.monotonic() + 20
    packets = []
    reports = []
    settling = False
    while True:
        try:
            event = console.wait(pattern, max(0, deadline - time.monotonic()))
        except TimeoutError:
            break
        print(f"{console.port.port} {event[0]}", flush=True)
        if event["major"] is not None:
            packets.append((int(event["major"]), int(event["minor"])))
        elif check_audio and event["samples"] is not None:
            reports.append(
                tuple(int(event[key]) for key in ("samples", "output", "underruns", "discarded"))
            )
        if packets and not check_audio:
            break
        if packets and reports and not settling:
            deadline = time.monotonic() + 2
            settling = True
    faults = []
    if packets != [(major, command)]:
        faults.append(f"{console.port.port} {action}: expected {(major, command)}, saw {packets}")
    if check_audio and (len(reports) != 1 or not all(reports[0][:2]) or any(reports[0][2:])):
        faults.append(f"{console.port.port} mixer major={major} minor={command}: {reports}")
    return faults


def pair(sender, receiver, *, check_audio=False):
    if sender.casefold() == receiver.casefold():
        raise ValueError("Two distinct boards are required")
    faults = []
    with contextlib.ExitStack() as stack:
        tx = open_console(stack, sender, "advertiser")
        rx = open_console(stack, receiver, "scanner")
        time.sleep(2)
        for major, command, restart in ((1, 1, False), (2, 2, False), (3, 1, False), (1, 2, True)):
            if restart:
                HardReset(tx.port, uses_usb=True)()
                wait_ready(tx, "advertiser")
                HardReset(rx.port, uses_usb=True)()
                wait_ready(rx, "scanner")
                try:
                    stale = rx.wait(r"beacon: received major=(\d+) minor=(\d+)", 3)
                except TimeoutError:
                    pass
                else:
                    raise AssertionError(f"Advertisement persisted across sender reboot {stale[0]}")
            tx.send("proof 0 0")
            ready = tx.wait(r"ui-proof: crc=\w+ .*?bar=(\d)")
            if ready[1] == "0":
                tx.send("tap 120 150")
                tx.wait(r"screen=0 bar=1 drawer=0")
            tx.send("tap 300 22")
            tx.wait(r"screen=0 bar=1 drawer=1")
            deadline = time.monotonic() + 5
            while True:
                tx.send("panel 0 0")
                panel = tx.wait(
                    r"ui-panel: crc=\w+ pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+)"
                )
                pixels, edge, page, rows = map(int, panel.groups())
                if (pixels, edge, page) == (160 * 240, 160, -1) and rows >= 2:
                    break
                if time.monotonic() >= deadline:
                    raise AssertionError(f"Hello/Bye drawer never presented {panel[0]}")
            tx.send(f"tap 280 {22 + 44 * (command - 1)}")
            faults.extend(observe(tx, "published", major, command, check_audio))
            faults.extend(observe(rx, "received", major, command, check_audio))
            try:
                duplicate = rx.wait(r"beacon: received major=(\d+) minor=(\d+)", 2)
            except TimeoutError:
                pass
            else:
                raise AssertionError(f"Unexpected repeat {duplicate[0]}")
    return faults


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--sender", required=True)
    cli.add_argument("--receiver", required=True)
    cli.add_argument("--check-audio", action="store_true")
    args = cli.parse_args()
    if faults := pair(args.sender, args.receiver, check_audio=args.check_audio):
        raise AssertionError(f"Beacon trial faults: {faults}")
