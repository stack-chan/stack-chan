"""Measure two media MiniApps with a touch-console CoreS3 and a paced local MP3.

The test selects mute and full volume. Preserve current settings before running.
"""

import argparse
import ipaddress
import json
import re
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import podcast_radio_cores3 as media
import serial
from esptool.reset import HardReset

cli = argparse.ArgumentParser(description=__doc__)
cli.add_argument("action", choices=("prepare", "check"))
cli.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
cli.add_argument("--http-port", type=int, default=8517)
cli.add_argument("--port", default="COM12")
cli.add_argument("--output", required=True, type=Path)
cli.add_argument("--compiler")
args = cli.parse_args()
fixture = args.output
address = str(args.bind), args.http_port
origin = f"http://{address[0]}:{address[1]}"
if args.action == "prepare":
    media.prepare(fixture, origin, args.compiler)
    with TemporaryDirectory() as tmp:
        source = Path(tmp) / "media.cpp"
        source.write_text(
            f"#define STACKCHAN_RADIO_FIXTURE {json.dumps(origin + '/')}\n"
            f"#define STACKCHAN_PODCAST_FEED {json.dumps(origin + '/feed.xml')}\n"
            f'#include "{(media.ROOT.parents[1] / "packages/examples/media_player/mod.cpp").as_posix()}"\n'
        )
        subprocess.run(
            [
                sys.executable,
                media.ROOT / "tools/mod.py",
                "build",
                source,
                media.ROOT.parents[1] / "packages/examples/podcast/xml/yxml.c",
                *(["--compiler", args.compiler] if args.compiler else []),
                "-o",
                fixture / "media-suite.scmod",
            ],
            check=True,
        )
    sys.exit(0)
if (fixture / "origin.txt").read_text().strip() != origin:
    cli.error("prepared endpoint does not match --bind and --http-port")
with (
    media.serving(address, fixture, origin) as feed,
    serial.Serial(port=None, baudrate=115200, timeout=0.15) as port,
):
    port.port = args.port
    port.dtr = port.rts = False
    port.open()
    port.reset_input_buffer()
    c = media.Console(port)
    HardReset(port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", 45)
    c.wait("Wi-Fi address", 45)
    c.wait(r"ui-lcd: presented screen=0 bar=0 drawer=0 apps=2")

    def face():
        c.tap(100, 120, media.FACE)

    def pixel(x, y, color):
        mark = len(c.lines)
        port.write(f"watch {x} {y}\n".encode("ascii"))
        c.wait(rf"ui-pixel: presented x={x} y={y} rgb565={color:04x}\b", start=mark)

    def enter(app):
        c.tap(254, 22, r"ui-lcd: presented screen=1")
        c.tap(120, 74 if app == "podcast" else 112, rf"screen=2 .*id={app}\b")

    def back():
        c.tap(22, 22, media.FACE)

    def volume(option):
        c.tap(298, 22)
        c.panel(-1, 2)
        c.tap(220, 22)
        c.panel(0, 5)
        c.tap(220, 66 + 44 * option)
        c.panel(-1, 2)
        c.tap(100, 120, media.FACE)

    def report(mark, label):
        match = c.wait(media.RELEASE, start=mark)
        values = tuple(map(int, match.groups()))
        print(label, "submitted/output/peak/underruns", values, flush=True)
        assert values[0] > 0 and values[1] > 0
        return values

    face()
    volume(3)
    enter("web-radio")
    pixel(245, 220, 0x9517)
    c.tap(50, 217)
    feed.progress(media.STATION, minimum=32768)
    mark = len(c.lines)
    c.tap(215, 217)
    assert report(mark, "mute preset")[2] == 0
    pixel(80, 217, 0xFFFF)
    c.tap(50, 217)
    run = feed.progress(media.STATION, 1, 32768)
    back()
    mark = len(c.lines)
    volume(0)
    before = run.sent
    feed.progress(media.STATION, 1, before + 32768)
    assert not any(re.search(media.RELEASE, line) for line in c.lines[mark:])
    enter("podcast")
    feed.progress("/feed.xml", minimum=len(feed.rss))
    pixel(85, 90, 0xE75E)
    c.tap(150, 107)
    pixel(5, 90, 0xE75E)
    c.tap(70, 95)
    pixel(80, 217, 0xFFFF)
    assert len(feed.streams[media.STATION]) == 2
    assert not any(re.search(media.RELEASE, line) for line in c.lines[mark:])
    mark = len(c.lines)
    c.tap(50, 217)
    assert report(mark, "radio to podcast after active 0 to 100 percent")[2] > 0
    track = feed.progress(media.TRACK, minimum=32768)
    back()
    enter("web-radio")
    pixel(245, 220, 0x9517)
    c.tap(80, 80)
    pixel(5, 124, 0xE75E)
    c.tap(80, 130)
    pixel(80, 217, 0xFFFF)
    assert len(feed.streams[media.SECOND_STATION]) == 0
    before = track.sent
    feed.progress(media.TRACK, minimum=before + 8192)
    mark = len(c.lines)
    c.tap(50, 217)
    assert report(mark, "podcast to second radio station")[2] > 0
    feed.progress(media.SECOND_STATION, minimum=32768)
    mark = len(c.lines)
    c.tap(215, 217)
    assert report(mark, "radio stop")[2] > 0
    back()
    with feed.cv:
        assert not feed.cv.wait_for(lambda: len(feed.streams[media.SECOND_STATION]) != 1, 2)
    print(
        "Both players, independent deferred RSS, selections, persisted mute and live gain, two-way ownership and stop passed.",
        flush=True,
    )
