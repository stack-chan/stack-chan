"""Exercise the local_peer_hello Drawer on two CoreS3s sharing an ESP-NOW channel.

Each board must have the touch-console host and local_peer_hello MOD installed.
"""

import argparse
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from itertools import pairwise

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


class Board(Console):
    def tap(self, x, y):
        self.send(f"tap {x} {y}")
        self.wait(rf"ui-touch: release x={x} y={y} event=\d+")

    def panel(self, page, edge):
        end = time.monotonic() + 5
        while time.monotonic() < end:
            self.send("panel 0 0")
            m = self.wait(r"ui-panel: crc=(\w+) pixels=(\d+) edge=(\d+) page=(-?\d+) rows=(\d+)")
            if int(m[3]) == edge and int(m[4]) == page:
                assert int(m[2]) == 38400 and int(m[5]) == (4 if page == 0 else 1)
                return m[1]
        raise AssertionError(f"{self.port.port} failed to display page {page} at x={edge}")

    def select_role(self, row):
        self.tap(110, 145)
        self.tap(300, 22)
        self.panel(-1, 160)
        self.tap(230, 26)
        self.panel(0, 160)
        self.tap(230, 66 + 44 * row)
        selected = self.panel(-1, 160)
        self.tap(100, 150)
        self.panel(-1, 321)
        print(
            self.port.port, ("stopped", "sender", "receiver")[row], "Drawer", selected, flush=True
        )
        return selected

    def ink(self, x, y):
        self.send(f"watch {x} {y}")
        return int(self.wait(rf"ui-pixel: presented x={x} y={y} rgb565=(\w+)")[1], 16)

    def messages(self, sender):
        # k8x12 at (34,194). The four pixels discriminate 1, 2, 3 and white space.
        digit_x = 106 if sender else 82
        ink, paper = 0, 0xFFFF
        signatures = [(ink, paper, ink, paper), (paper, ink, ink, paper), (paper, ink, paper, ink)]
        times = []
        for number, expected in enumerate(signatures, 1):
            end = time.monotonic() + (22 if number == 1 else 5)
            while time.monotonic() < end:
                actual = tuple(
                    self.ink(digit_x + x, 194 + y) for x, y in ((1, 2), (2, 2), (1, 6), (2, 6))
                )
                if actual == expected:
                    # Distinguish the first glyph of "送信: hello world " and "hello world ".
                    if self.ink(34, 196) != (paper if sender else ink):
                        continue
                    times.append(time.monotonic())
                    print(self.port.port, "sent" if sender else "received", number, flush=True)
                    break
            else:
                raise TimeoutError(
                    f"{self.port.port} missed message {number}, last pixels {actual}"
                )
        for before, after in pairwise(times):
            assert 1.5 <= after - before <= 4.5, times
        print(
            self.port.port,
            "message intervals (s)",
            *(round(b - a, 2) for a, b in pairwise(times)),
            flush=True,
        )

    def stopped(self):
        selected = self.select_role(0)
        # A black and white reference for 停 in "P2P: 停止".
        assert [self.ink(x, y) for x, y in ((55, 197), (57, 199), (59, 203))] == [0, 0, 0xFFFF]
        return selected


def run(first, second):
    if first.casefold() == second.casefold():
        raise ValueError("Choose two different serial ports")
    with ExitStack() as stack:
        boards = []
        for name in (first, second):
            connection = serial.Serial(port=None, baudrate=115200, timeout=0.2)
            connection.port = name
            connection.dtr = connection.rts = False
            connection.open()
            stack.callback(connection.close)
            HardReset(connection, uses_usb=True)()
            c = Board(connection)
            c.wait(r"mod-boot: ready slot=", 45)
            boards.append(c)
        with ThreadPoolExecutor(max_workers=2) as workers:
            for sender, receiver in (boards, boards[::-1]):
                receiver.select_role(2)
                sender.select_role(1)
                a = workers.submit(receiver.messages, False)
                b = workers.submit(sender.messages, True)
                a.result()
                b.result()
                receiver.stopped()
                sender.stopped()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--first", required=True)
    parser.add_argument("--second", required=True)
    args = parser.parse_args()
    run(args.first, args.second)
