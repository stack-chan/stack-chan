"""Check the LVGL drawer_screen MOD on a USB-connected CoreS3 with the touch console."""

import argparse
import re
import time

import serial
from esptool.reset import HardReset


class Console:
    def __init__(self, port):
        self.port = port

    def send(self, command):
        self.port.write(f"{command}\n".encode())

    def wait(self, pattern, timeout=5):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                if not self.port.is_open:
                    self.port.open()
                line = self.port.readline().decode(errors="replace").strip()
            except serial.SerialException:
                self.port.close()
                time.sleep(0.2)
                continue
            if re.search(
                r"Guru Meditation|stack overflow in task|abort\(\)|assert failed|MOD event .* failed|\[trap\]|mod-boot: (reject|recovery)|UI event queue full",
                line,
            ):
                raise RuntimeError(line)
            found = re.search(pattern, line)
            if found:
                return found
        raise TimeoutError(f"CoreS3 did not report {pattern}")

    def frame(self):
        self.send("proof 0 0")
        match = self.wait(r"\((\d+)\) ui-proof: crc=([0-9a-fA-F]+)")
        return int(match[1]), int(match[2], 16)

    def pixel(self, x, y, expected):
        self.send(f"watch {x} {y}")
        self.wait(rf"ui-pixel: presented x={x} y={y} rgb565={expected:04x}\b")

    def open(self, check_pixels=False):
        self.send("tap 120 150")
        self.send("tap 300 22")
        self.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
        self.pixel(180, 230, 0x2125)
        self.send("tap 235 22")
        self.wait(r"ui-lcd: presented screen=3 bar=\d drawer=0")
        if not check_pixels:
            return
        self.pixel(12, 150, 0xFFFF)
        self.pixel(32, 70, 0xDEFB)
        self.pixel(32, 186, 0xDEFB)

    def back(self):
        self.send("tap 160 70")
        self.wait(r"ui-lcd: presented screen=0 bar=\d drawer=0")

    def message(self):
        self.send("tap 160 190")
        found = self.wait(r"\((\d+)\) ui-touch: release x=160 y=190")
        return int(found[1])

    def stable(self, match, timeout_ms=700):
        first, _ = self.frame()
        previous = None
        while True:
            ms, crc = self.frame()
            if match(crc) and crc == previous:
                return ms, crc
            if ms - first > timeout_ms:
                raise AssertionError(
                    f"Requested message did not stabilize (last LCD CRC {crc:08x})"
                )
            previous = crc

    def stays(self, expected, until):
        while True:
            ms, crc = self.frame()
            assert crc == expected, f"LCD changed at {ms} ms: {crc:08x}, expected {expected:08x}"
            if ms >= until:
                return

    def returns_ready(self, start, hello, ready):
        while True:
            ms, crc = self.frame()
            if crc == ready:
                elapsed = ms - start
                assert 1400 <= elapsed <= 1800, f"Message visible for {elapsed} ms"
                print(f"Hello! -> Ready in {elapsed} ms (device clock)", flush=True)
                return
            assert ms - start < 1800 and crc == hello, (ms - start, hex(crc))


def run(c, args):
    c.wait(r"mod-boot: ready slot=", 45)
    c.open(check_pixels=True)
    _, ready = c.stable(lambda crc: True)
    start = c.message()
    _, hello = c.stable(lambda crc: crc != ready)
    if args.ready_crc is not None:
        assert (ready, hello) == (args.ready_crc, args.hello_crc)
    print(f"LCD RGB565 Ready={ready:08x} Hello!={hello:08x}", flush=True)
    c.returns_ready(start, hello, ready)
    for _ in range(3):
        old_start = c.message()
        c.stable(lambda crc: crc == hello)
        c.send("defer 160 190")
        held = c.wait(r"ui-replay: held session=(\d+)")[1]
        c.back()
        c.open()
        assert c.frame()[1] == ready
        c.send("again 0 0")
        queued = c.wait(r"ui-replay: queued session=(\d+)")[1]
        assert queued == held
        ms, crc = c.frame()
        assert crc == ready
        c.stays(ready, old_start + 500)
        new_start = c.message()
        assert 350 <= new_start - old_start < 1500, (
            f"Missed overlapping timer deadlines ({new_start - old_start} ms)"
        )
        c.stable(lambda crc: crc == hello)
        c.returns_ready(new_start, hello, ready)
        c.back()
        c.open()
        c.stable(lambda crc: crc == ready)
    c.back()
    print(
        "Three close/reopen cycles isolated the old tap and timer. LCD returned to the face.",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--ready-crc", type=lambda value: int(value, 16))
    parser.add_argument("--hello-crc", type=lambda value: int(value, 16))
    args = parser.parse_args()
    if (args.ready_crc is None) != (args.hello_crc is None):
        parser.error("provide both reference CRCs")
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        run(Console(port), args)


if __name__ == "__main__":
    main()
