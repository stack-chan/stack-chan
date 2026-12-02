"""Compare default-behavior's full-screen settings against original 320x240 LCD coordinates."""

import argparse
import time

BG, SURFACE, PRESSED, BORDER, ACCENT, WHITE = 0x1082, 0x2125, 0x31A7, 0x4A8B, 0x45FD, 0xFFFF


def action_corners(pixel):
    for left, fill in ((8, SURFACE), (164, 0x464F)):
        for x, sx in ((left, 1), (left + 147, -1)):
            for y, sy in ((76, 1), (119, -1)):
                for dx, dy in ((0, 0), (2, 0), (0, 2)):
                    pixel(x + sx * dx, y + sy * dy, BG)
                for dx, dy in ((6, 0), (0, 6), (4, 2)):
                    pixel(x + sx * dx, y + sy * dy, fill)
                edge = (0x18C3, 0x1904) if fill == SURFACE else (0x22C7, 0x34AB)
                pixel(x + sx * 3, y, edge[0])
                pixel(x + sx * 4, y, edge[1])


def knob(pixel, percent):
    center = 24 + (272 * percent + 50) // 100
    for x in (center - 7, center + 6):
        pixel(x, 113, WHITE)
        pixel(x, 134, WHITE)
        pixel(x, 112, BG)
        pixel(x, 135, BG)
    pixel(center - 8, 117, BG)
    pixel(center + 7, 117, BG)
    if center - 8 >= 24:
        pixel(24, 122, ACCENT)
        pixel(center - 8, 125, ACCENT)
    if center + 7 <= 295:
        pixel(center + 7, 122, BORDER)
        pixel(295, 125, BORDER)


def preset_capture(path, frame):
    data = (path / f"frame-{frame:03d}.rgba").read_bytes()
    if len(data) != 320 * 240 * 4:
        raise ValueError("Expected a 320x240 simulator framebuffer")

    def pixel(x, y, expected):
        i = 4 * (y * 320 + x)
        b, g, r = data[i : i + 3]
        actual = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        if actual != expected:
            raise AssertionError(f"XS pixel ({x},{y}) expected {expected:04x}, got {actual:04x}")

    return pixel


def run(c, connected=False):
    from esptool.reset import HardReset

    def reset():
        c.port.reset_input_buffer()
        HardReset(c.port, uses_usb=True)()
        c.wait(r"mod-boot: ready slot=", 45)

    def menu():
        reset()
        c.pixel(170, 205, SURFACE)
        c.send("tap 238 206")
        c.wait(r"ui-touch: release x=238 y=206")
        c.pixel(318, 82, SURFACE)
        c.pixel(318, 83, PRESSED)

    def volume():
        menu()
        c.send("tap 160 106")
        return int(c.wait(r"ui-slider: mounted value=(\d+)")[1])

    try:
        menu()
        c.send("down 270 62")
        c.pixel(318, 82, PRESSED)
        c.pixel(318, 83, BORDER)
        c.send("up 270 62")
        link = "1" if connected else "[01]"
        online = int(c.wait(rf"ui-wifi: state=\d+ count=\d+ online=({link})", 35)[1])
        action_corners(c.pixel)
        c.pixel(315, 165, BG)
        c.pixel(315, 205, BG)
        c.send("down 36 90")
        c.pixel(30, 85, PRESSED)
        c.send("move 44 90")
        c.pixel(30, 85, PRESSED)
        c.send("move 45 90")
        c.pixel(30, 85, SURFACE)
        c.send("move 36 90")
        c.pixel(30, 85, SURFACE)
        c.send("up 36 90")
        c.wait(r"ui-touch: release x=36 y=90 event=0\b")
        c.send("tap 36 90")
        scan = c.wait(r"ui-wifi: state=2 count=(\d+) online=(\d)", 20)
        count, after = map(int, scan.groups())
        if not count or online != after:
            raise AssertionError(f"Scan returned {count} APs, connectivity {online} -> {after}")
        c.pixel(315, 159, SURFACE)
        c.pixel(315, 165, PRESSED)
        c.pixel(10, 150, WHITE)
        c.pixel(13, 154, WHITE)
        c.pixel(14, 154, SURFACE)
        offset = min(9, max(0, count * 40 - 114))
        c.send("down 180 180")
        c.send("move 180 171")
        c.pixel(315, 165 - offset, PRESSED)
        c.send("move 180 112")
        c.send("up 180 112")
        print(f"Wi-Fi scan returned {count} APs, online={after}, nine-pixel drag cancelled.")

        saved = volume()
        knob(c.pixel, saved)
        origin = 24 + (272 * saved + 50) // 100
        c.send(f"down {origin} 124")
        for x in (5, 75, 239, 315, origin):
            percent = min(100, max(0, ((x - 24) * 100 + 136) // 272))
            c.send(f"move {x} 124")
            knob(c.pixel, percent)
        c.send(f"up {origin} 124")
        c.wait(rf"ui-touch: release x={origin} y=124")
        actual = volume()
        if actual != saved:
            raise AssertionError(f"Volume was {saved}%, reboot mounted {actual}%")
        knob(c.pixel, saved)
        print(
            f"Volume draft passed at both limits and intermediate points, reboot retained {saved}%."
        )
    finally:
        reset()


def main():
    from pathlib import Path

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--connected",
        action="store_true",
        help="wait for the saved Wi-Fi connection before scanning",
    )
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--port")
    target.add_argument("--xs-captures", type=Path)
    args = parser.parse_args()
    if args.xs_captures:
        action_corners(preset_capture(args.xs_captures, 2))
        knob(preset_capture(args.xs_captures, 3), 50)
        print("Original XS Wi-Fi corners and 50% volume framebuffer match.")
        return

    import sys

    import serial
    from drawer_screen_cores3 import Console

    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
    from firmware import device_lock

    with device_lock(args.port), serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        time.sleep(0.2)
        run(Console(port), args.connected)


if __name__ == "__main__":
    main()
