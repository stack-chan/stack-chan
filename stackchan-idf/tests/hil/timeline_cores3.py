"""Measure presented panel and widget edges during 180 ms Timeline transitions on CoreS3."""

import argparse
from dataclasses import dataclass

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


@dataclass
class Frame:
    mode: int
    x: int
    sample: int
    shown: int
    target: int
    start: int
    source: int

    @classmethod
    def next(cls, console, mode):
        pattern = (
            rf"ui-edge: mode=({mode}) x=(\d+) sample=(\d+) shown=(\d+) "
            r"target=(\d+) start=(\d+) from=(\d+)"
        )
        return cls(*map(int, console.wait(pattern).groups()))


def eased(source, target, elapsed):
    fraction = min(1, max(0, elapsed / 180))
    return target + (source - target) * (1 - fraction) ** 2


@dataclass
class Transition:
    owner: str
    handle: int
    revision: int
    start: int
    source: int
    target: int

    @classmethod
    def begin(cls, console, owner, target):
        pattern = (
            rf"ui-timeline: begin owner=({owner}) handle=(\d+) revision=(\d+) "
            r"start=(\d+) from=(-?\d+) to=(-?\d+) duration=(\d+) curve=(\d+)"
        )
        observed, *values = console.wait(pattern).groups()
        handle, revision, start, source, to, duration, curve = map(int, values)
        assert (to, duration, curve) == (target, 180, 1), (to, duration, curve)
        return cls(observed, handle, revision, start, source, to)


def measure(console, track, mode, reverse=False):
    positions = set()
    delays = []
    last_sample = None
    first_lcd_us = last_lcd_us = None
    lcd_errors = []
    for _ in range(100):
        frame = Frame.next(console, mode)
        if first_lcd_us is None:
            first_lcd_us = frame.shown
            if reverse:
                console.send("tap 70 140" if track.target == 160 else "tap 100 160")
        lcd_elapsed = (frame.shown - first_lcd_us) / 1000
        interval = (frame.shown - last_lcd_us) / 1000 if last_lcd_us is not None else 0.0
        last_lcd_us = frame.shown
        elapsed = frame.sample - track.start
        presented = frame.shown / 1000 - track.start
        delay = presented - elapsed
        expected = eased(track.source, track.target, elapsed)
        lcd_expected = eased(track.source, track.target, lcd_elapsed)
        if mode == 0:
            lcd_expected = min(320, lcd_expected)
            expected = min(320, expected)
            assert frame.target == int(track.target == 160) and frame.source == track.source, frame
        print(
            f"{track.owner}#{track.handle}.{track.revision} sample={elapsed} ms "
            f"shown={presented:.3f} ms sample_to_LCD={delay:.3f} ms "
            f"x={frame.x} expected={expected:.2f} first_LCD_elapsed={lcd_elapsed:.3f} ms "
            f"LCD_interval={interval:.3f} ms LCD_expected={lcd_expected:.2f} "
            f"LCD_error={frame.x - lcd_expected:+.2f} px",
            flush=True,
        )
        if last_sample is None:
            assert elapsed == 0, ("missing first presented frame", track, frame)
        else:
            assert elapsed > last_sample and interval > 0, (track, frame)
        if mode == 0:
            # The transferred edge includes frame-to-frame variation in LCD transfer time.
            lcd_errors.append(abs(frame.x - lcd_expected))
            assert lcd_errors[-1] <= 5.0, ("presented Drawer path", track, frame, lcd_expected)
        assert delay >= 0 and abs(frame.x - expected) <= 1.01, (track, frame, expected)
        last_sample = elapsed
        delays.append(delay)
        if 0 < elapsed < 180:
            positions.add(frame.x)
        if reverse and 4 < abs(frame.x - track.source) and 12 < abs(frame.x - track.target):
            return track
        if elapsed >= 180:
            assert not reverse, ("missed requested reversal", track)
            assert frame.x == min(320, track.target) and len(positions) >= 2, (track, frame)
            assert 180 <= presented <= 270, (track, frame)
            print(
                f"{track.owner} {track.source}->{track.target}: endpoint LCD completion "
                f"{presented:.3f} ms; sampling to LCD completion "
                f"{min(delays):.3f}..{max(delays):.3f} ms; "
                f"first-to-last LCD={lcd_elapsed:.3f} ms"
                + (f"; max LCD position error={max(lcd_errors):.2f} px" if lcd_errors else ""),
                flush=True,
            )
            return track
    raise AssertionError(f"Missing endpoint for {track}")


def drawer(console, target, source=None, previous=None, reverse=False):
    track = Transition.begin(console, "host", target)
    if source is not None:
        assert track.source == source, track
    else:
        assert 160 < track.source < 321, track
    if previous is not None:
        assert track.handle == previous.handle and track.revision != previous.revision, track
    return measure(console, track, 0, reverse)


def widget(console, source, target):
    console.send("tap 160 190")
    track = Transition.begin(console, "mod", target)
    assert track.source == source, track
    measure(console, track, 1)


def run(c):
    c.wait(r"mod-boot: ready slot=", 45)
    c.send("edge 0 230")
    initial = Frame.next(c, 0)
    assert initial.x == 320 and initial.target == 0
    c.send("tap 100 160")
    opened = drawer(c, 160, source=321)
    c.send("tap 70 140")
    hidden = drawer(c, 321, source=160, previous=opened)
    c.send("tap 100 160")
    outgoing = drawer(c, 160, source=321, previous=hidden, reverse=True)
    turning = drawer(c, 321, previous=outgoing, reverse=True)
    drawer(c, 160, previous=turning)
    c.send("tap 235 22")
    c.wait(r"ui-lcd: presented screen=3")
    c.send("edge 1 110")
    for _ in range(90):
        if Frame.next(c, 1).x == 20:
            break
    else:
        raise AssertionError("Missing cyan widget at x=20")
    widget(c, 20, 252)
    widget(c, 252, 20)
    c.send("edge 2 0")
    c.send("tap 160 64")
    c.wait(r"ui-lcd: presented screen=0")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        run(Console(port))


if __name__ == "__main__":
    main()
