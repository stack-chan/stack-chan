"""Serve a paced local MP3 and verify an installed Podcast or WebRadio MOD over USB."""

import argparse
import ipaddress
import json
import re
import socket
import subprocess
import sys
import threading
import time
from collections import defaultdict
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
STATION = "/groovesalad-128-mp3"
SECOND_STATION = "/dronezone-128-mp3"
TRACK = "/episode.mp3"
RELEASE = r"voice-render: lease_us=.*?submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)"
FACE = r"ui-lcd: presented screen=0 bar=1 drawer=0"
APP = r"ui-lcd: presented screen=2 .*id=podcast\b"


def prepare(folder, origin, compiler):
    folder.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            "ffmpeg",
            "-hide_banner",
            "-loglevel",
            "error",
            "-y",
            "-f",
            "lavfi",
            "-i",
            "sine=frequency=440:duration=60",
            "-ar",
            "44100",
            "-ac",
            "1",
            "-c:a",
            "libmp3lame",
            "-b:a",
            "128k",
            "-write_xing",
            "0",
            str(folder / "tone.mp3"),
        ],
        check=True,
    )
    decoded = subprocess.check_output(
        ["ffmpeg", "-v", "error", "-i", str(folder / "tone.mp3"), "-f", "s16le", "-ac", "1", "-"]
    )
    (folder / "tone.samples").write_text(str(len(decoded) // 2), encoding="ascii")
    with TemporaryDirectory() as tmp:
        for package, relative, define, endpoint in (
            ("podcast", "podcast/mod.cpp", "STACKCHAN_PODCAST_FEED", "/feed.xml"),
            ("web_radio", "web_radio/mod.cpp", "STACKCHAN_RADIO_FIXTURE", "/"),
            ("web_radio_monitor", "web_radio/tests/monitor.cpp", "STACKCHAN_RADIO_FIXTURE", "/"),
        ):
            src = ROOT.parents[1] / "packages/examples" / relative
            wrapper = Path(tmp) / f"{package}.cpp"
            wrapper.write_text(
                f'#define {define} {json.dumps(origin + endpoint)}\n#include "{src.as_posix()}"\n'
            )
            sources = [wrapper, src.parent / "xml/yxml.c"] if package == "podcast" else [wrapper]
            subprocess.run(
                [
                    sys.executable,
                    ROOT / "tools/mod.py",
                    "build",
                    *sources,
                    *(["--compiler", compiler] if compiler else []),
                    "-o",
                    folder / f"{package}.scmod",
                ],
                check=True,
            )
    (folder / "origin.txt").write_text(origin, encoding="ascii")


class Stream:
    def __init__(self):
        self.sent = 0
        self.started = self.last_write = None
        self.cut = threading.Event()


class Feed(ThreadingHTTPServer):
    def __init__(self, address, folder, origin):
        self.folder = folder
        self.streams = defaultdict(list)
        self.cv = threading.Condition()
        self.audio = (folder / "tone.mp3").read_bytes()
        self.rss = (
            f'<rss version="2.0" xmlns:itunes="urn:itunes"><channel><item><title>Episode 1</title>'
            f'<enclosure type="audio/mpeg" url="{origin}{TRACK}"/>'
            f"<itunes:duration>01:00</itunes:duration></item></channel></rss>"
        ).encode()
        super().__init__(address, Handler)

    def progress(self, path, index=0, minimum=0, timeout=45):
        def ready():
            return len(self.streams[path]) > index and self.streams[path][index].sent >= minimum

        with self.cv:
            if not self.cv.wait_for(ready, timeout):
                raise TimeoutError(
                    f"no HTTP progress for {path}, connection {index + 1}, {minimum} bytes"
                )
            return self.streams[path][index]


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        feed = self.server
        if self.path not in ("/feed.xml", TRACK, STATION, SECOND_STATION):
            self.send_error(404)
            return
        stream = Stream()
        with feed.cv:
            feed.streams[self.path].append(stream)
            feed.cv.notify_all()
        xml = self.path == "/feed.xml"
        body = feed.rss if xml else feed.audio
        self.send_response(200)
        self.send_header("Content-Type", "application/rss+xml" if xml else "audio/mpeg")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            for offset in range(0, len(body), 2048):
                if stream.cut.is_set():
                    self.connection.shutdown(socket.SHUT_RDWR)
                    return
                chunk = body[offset : offset + 2048]
                self.wfile.write(chunk)
                now = time.monotonic()
                with feed.cv:
                    if stream.started is None:
                        stream.started = now
                    stream.last_write = now
                    stream.sent += len(chunk)
                    feed.cv.notify_all()
                if not xml:
                    due = stream.started + stream.sent / 16000
                    stream.cut.wait(max(0, due - time.monotonic()))
        except OSError:
            return


@contextmanager
def serving(address, folder, origin):
    with Feed(address, folder, origin) as server:
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server
        finally:
            with server.cv:
                for requests in server.streams.values():
                    for stream in requests:
                        stream.cut.set()
            server.shutdown()
            worker.join()


class Console:
    def __init__(self, port):
        self.port = port
        self.lines = []

    def wait(self, expr, timeout=20, start=0):
        deadline = time.monotonic() + timeout
        for line in self.lines[start:]:
            if match := re.search(expr, line):
                return match
        while time.monotonic() < deadline:
            line = self.port.readline().decode(errors="replace")
            if re.search(r"\[trap\]|Guru Meditation|assert failed|MOD event(?: \d+)? failed", line):
                raise RuntimeError(line.strip())
            if any(
                key in line
                for key in (
                    "ui-lcd:",
                    "ui-touch:",
                    "ui-panel:",
                    "ui-pixel:",
                    "ui-heap:",
                    "voice-render: lease_us=",
                    "mod-boot:",
                    "Wi-Fi address",
                )
            ):
                self.lines.append(line)
                if "ui-lcd:" in line or "ui-touch:" in line or "mod-boot:" in line:
                    print(line.partition(" view=")[0].strip(), flush=True)
                if match := re.search(expr, line):
                    return match
        raise TimeoutError(f"no device observation matching {expr}")

    def tap(self, x, y, expr=None):
        mark = len(self.lines)
        self.port.write(f"tap {x} {y}\n".encode("ascii"))
        self.wait(expr or rf"ui-touch: release x={x} y={y}\b", start=mark)

    def release(self, mark, action, *, timeout=20, expected_samples=None):
        match = self.wait(RELEASE, timeout=timeout, start=mark)
        submitted, output, peak, underruns = map(int, match.groups())
        if not (submitted > 0 and output > 0 and peak > 0):
            raise RuntimeError(f"inaudible or empty stream after {action}")
        print(
            f"{action}: submitted={submitted} output={output} peak={peak} underruns={underruns}",
            flush=True,
        )
        if expected_samples is not None:
            if submitted != expected_samples:
                raise AssertionError(
                    f"{action} submitted {submitted} of {expected_samples} samples"
                )
            expected_output = round(expected_samples * 48000 / 44100)
            if abs(output - expected_output) > 256:
                raise AssertionError(f"{action} mixed {output} of {expected_output} output frames")
        return underruns

    def heap(self, phase):
        mark = len(self.lines)
        self.port.write(b"proof 0 0\n")
        row = self.wait(r"ui-heap: free=(\d+) largest=(\d+)", start=mark)
        print(f"{phase}: internal free={row[1]} largest={row[2]}", flush=True)

    def panel(self, page, rows):
        deadline = time.monotonic() + 6
        while time.monotonic() < deadline:
            mark = len(self.lines)
            self.port.write(b"panel 0 0\n")
            row = self.wait(
                r"ui-panel: crc=\w+ pixels=\d+ edge=(\d+) page=(-?\d+) rows=(\d+)", start=mark
            )
            if tuple(map(int, row.groups())) == (160, page, rows):
                return
        raise AssertionError(f"Drawer did not present page {page} with {rows} rows")

    def choose_station(self, option):
        self.tap(298, 22)
        self.panel(-1, 1)
        self.tap(220, 22)
        self.panel(0, 10)
        mark = len(self.lines)
        self.tap(220, 66 + 44 * option)
        self.panel(-1, 1)
        return mark


def podcast(c, feed):
    c.tap(100, 120, FACE)

    def finished(mark, action, **checks):
        if c.release(mark, action, **checks):
            raise AssertionError(f"{action} had playback underruns")

    def enter():
        c.tap(254, 22, r"ui-lcd: presented screen=1")
        c.tap(130, 74, APP)

    enter()
    feed.progress("/feed.xml", minimum=len(feed.rss))

    def pixel(x, y, color):
        mark = len(c.lines)
        c.port.write(f"watch {x} {y}\n".encode())
        c.wait(rf"ui-pixel: presented x={x} y={y} rgb565={color:04x}\b", start=mark)

    def play():
        pixel(12, 206, 0x231D)
        c.tap(50, 217)

    def stop():
        pixel(168, 206, 0x231D)
        c.tap(215, 217)

    pixel(305, 114, 0xE75E)
    c.tap(150, 107)
    pixel(8, 95, 0xE75E)
    c.tap(70, 95)
    pixel(80, 217, 0xFFFF)
    play()
    first = feed.progress(TRACK, minimum=32768)
    c.tap(22, 22, FACE)
    after_back = first.sent
    feed.progress(TRACK, minimum=after_back + 32768)
    enter()
    if any(re.search(RELEASE, line) for line in c.lines):
        raise RuntimeError("Podcast released playback while returning to the face")
    mark = len(c.lines)
    stop()
    finished(mark, "Podcast stop after returning from the face")
    play()
    second = feed.progress(TRACK, 1, 32768)
    mark = len(c.lines)
    second.cut.set()
    finished(mark, "Podcast interrupted HTTP response")
    play()
    feed.progress(TRACK, 2, 32768)
    mark = len(c.lines)
    stop()
    finished(mark, "Podcast replay and stop")
    expected = int((feed.folder / "tone.samples").read_text(encoding="ascii"))
    mark = len(c.lines)
    play()
    last = feed.progress(TRACK, 3, 32768)
    finished(mark, "Podcast natural EOF", timeout=80, expected_samples=expected)
    with feed.cv:
        assert last.sent == len(feed.audio)
        elapsed = last.last_write - last.started
        kbps = (last.sent - 2048) * 8 / elapsed / 1000
    print(f"complete finite episode: {kbps:.2f} kbps over {elapsed:.2f}s", flush=True)
    assert 126 <= kbps <= 130
    c.tap(22, 22, FACE)


def radio(c, feed):
    first = feed.progress(STATION, minimum=32768)
    mark = len(c.lines)
    first.cut.set()
    c.release(mark, "WebRadio interrupted HTTP response")
    feed.progress(STATION, 1, 32768)
    c.tap(100, 120, FACE)
    mark = c.choose_station(2)
    c.release(mark, "WebRadio reconnect and change to Drone Zone")
    feed.progress(SECOND_STATION, minimum=32768)
    c.tap(100, 120, FACE)
    mark = c.choose_station(0)
    assert c.release(mark, "WebRadio drawer stop") == 0
    with feed.cv:
        if feed.cv.wait_for(
            lambda: len(feed.streams[STATION]) > 2 or len(feed.streams[SECOND_STATION]) > 1,
            2.5,
        ):
            raise RuntimeError("WebRadio reconnected after an explicit stop")


def radio_stats(c, feed, cut):
    first = feed.progress(STATION, minimum=8192)
    c.tap(100, 120, FACE)
    c.tap(254, 22, r"ui-lcd: presented screen=1")
    mark = len(c.lines)
    c.tap(120, 74, r"screen=2 .*id=radio-stats")
    c.tap(100, 150, r"view=audio probe busy")
    c.heap("radio streaming")
    mark = len(c.lines)
    c.tap(100, 150)
    first_underruns = None
    while True:
        row = c.wait(r"view=audio O=(\d+) U=(\d+)", start=mark)
        mark = len(c.lines)
        output, underruns = map(int, row.groups())
        print(f"regular stream: output={output} underruns={underruns}", flush=True)
        if first_underruns is None:
            first_underruns = underruns
        if output >= 480000:
            break
    print(f"startup={first_underruns} regular delta={underruns - first_underruns}", flush=True)
    with feed.cv:
        elapsed = first.last_write - first.started
        kbps = (first.sent - 2048) * 8 / elapsed / 1000
    print(f"fixture delivery: {kbps:.2f} kbps over {elapsed:.2f}s", flush=True)
    assert 126 <= kbps <= 130, "fixture did not sustain the intended 128 kbps"
    if cut:
        first.cut.set()
        terminal = c.release(mark, "measured HTTP cut")
    else:
        c.tap(22, 22, FACE)
        mark = c.choose_station(0)
        terminal = c.release(mark, "measured drawer stop")
        c.heap("radio stopped")
        c.tap(100, 120, FACE)
        c.tap(254, 22, r"ui-lcd: presented screen=1")
        c.tap(120, 74, r"screen=2 .*id=radio-stats")
        c.tap(100, 150, r"view=audio probe ready")
        c.heap("second audio owner")
        mark = len(c.lines)
        c.tap(22, 22, FACE)
        c.release(mark, "second audio owner release")
        c.heap("second audio owner released")
    print(f"terminal delta={terminal - underruns}", flush=True)
    assert underruns == 0, "regular WebRadio playback underrun"
    if not cut:
        assert terminal == 0, "WebRadio stop underrun"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "action", choices=("prepare", "podcast", "web_radio", "radio_stats_cut", "radio_stats_stop")
    )
    p.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    p.add_argument("--http-port", type=int, default=8517)
    p.add_argument("--output", required=True, type=Path)
    p.add_argument("--port", default="COM12")
    p.add_argument("--compiler")
    args = p.parse_args()
    address = str(args.bind), args.http_port
    origin = f"http://{address[0]}:{address[1]}"
    if args.action == "prepare":
        prepare(args.output, origin, args.compiler)
        return
    if (args.output / "origin.txt").read_text(encoding="ascii") != origin:
        p.error("--bind and --http-port must match the prepared MODs")
    import serial
    from esptool.reset import HardReset

    with (
        serving(address, args.output, origin) as feed,
        serial.Serial(port=None, baudrate=115200, timeout=0.15) as port,
    ):
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        port.reset_input_buffer()
        c = Console(port)
        HardReset(port, uses_usb=True)()
        c.wait(r"mod-boot: ready slot=", 45)
        c.wait(r"ui-lcd: presented screen=0", 30)
        c.wait(r"Wi-Fi address", 45)
        apps = int(args.action != "web_radio")
        c.wait(rf"ui-lcd: presented screen=0 bar=0 drawer=0 apps={apps}\b", 12)
        if args.action.startswith("radio_stats_"):
            radio_stats(c, feed, args.action == "radio_stats_cut")
        else:
            (podcast if args.action == "podcast" else radio)(c, feed)


if __name__ == "__main__":
    main()
