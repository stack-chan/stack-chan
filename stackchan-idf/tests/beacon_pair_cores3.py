"""Exercise two preinstalled beacon MODs through CoreS3 touch consoles."""

import argparse
import contextlib
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def open_console(stack, name):
    port = serial.Serial(port=None, baudrate=115200, timeout=0.2)
    port.port = name
    port.dtr = port.rts = False
    port.open()
    stack.callback(port.close)
    HardReset(port, uses_usb=True)()
    console = Console(port)
    console.wait(r"mod-boot: ready slot=", 45)
    return console


def pair(sender, receiver):
    if sender.casefold() == receiver.casefold():
        raise ValueError("Two distinct boards are required")
    with contextlib.ExitStack() as stack:
        tx = open_console(stack, sender)
        rx = open_console(stack, receiver)
        time.sleep(2)
        for major, command, restart in ((1, 1, False), (2, 2, False), (3, 1, False), (1, 2, True)):
            if restart:
                HardReset(tx.port, uses_usb=True)()
                tx.wait(r"mod-boot: ready slot=", 45)
                HardReset(rx.port, uses_usb=True)()
                rx.wait(r"mod-boot: ready slot=", 45)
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
            tx.wait(rf"beacon: published major={major} minor={command}\b", 20)
            packet = rx.wait(r"beacon: received major=(\d+) minor=(\d+)", 20)
            if (int(packet[1]), int(packet[2])) != (major, command):
                raise AssertionError(f"Unexpected received packet {packet[0]}")
            try:
                duplicate = rx.wait(r"beacon: received major=(\d+) minor=(\d+)", 2)
            except TimeoutError:
                pass
            else:
                raise AssertionError(f"Unexpected repeat {duplicate[0]}")
            print(f"{sender} -> {receiver} major={major} minor={command}", flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--sender", required=True)
    cli.add_argument("--receiver", required=True)
    args = cli.parse_args()
    pair(args.sender, args.receiver)
