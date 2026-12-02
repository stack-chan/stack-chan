"""Probe redirected RSS and fallback JPEG pixels on a CoreS3 touch-console host."""

import argparse
import contextlib
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import podcast_radio_cores3 as media
import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


class Feed(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.paths.append(self.path)
        print("HTTP", self.path, flush=True)
        if self.path in ("/feed.xml", "/shows/image"):
            self.send_response(302)
            self.send_header(
                "Location", {"/feed.xml": "shows/list", "/shows/image": "red.jpg"}[self.path]
            )
            self.end_headers()
            return
        if self.path == "/shows/list":
            kind = "application/rss+xml"
            data = b"""<rss version="2.0" xmlns:itunes="urn:itunes"><channel><itunes:image href="image"/>
                <item><title>Artwork test</title><guid>1</guid><itunes:image href="missing.jpg"/>
                <enclosure type="audio/mpeg" url="track.mp3"/></item>
                <item><title>Slow</title><guid>2</guid><itunes:image href="slow.jpg"/>
                <enclosure type="audio/mpeg" url="two.mp3"/></item>
                <item><title>New</title><guid>3</guid><itunes:image href="blue.jpg"/>
                <enclosure type="audio/mpeg" url="three.mp3"/></item></channel></rss>"""
        elif self.path in ("/shows/red.jpg", "/shows/slow.jpg", "/shows/blue.jpg"):
            kind = "image/jpeg"
            data = self.server.blue if self.path.endswith("blue.jpg") else self.server.picture
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if self.path == "/shows/slow.jpg":
            self.wfile.write(data[:16])
            self.server.partial.set()
            if not self.server.resume.wait(12):
                return
            data = data[16:]
        with contextlib.suppress(BrokenPipeError, ConnectionResetError):
            self.wfile.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", required=True)
    parser.add_argument("--http-port", type=int, default=8517)
    parser.add_argument("--standalone", action="store_true", help="Expect the single Podcast app")
    parser.add_argument("--port", required=True)
    parser.add_argument(
        "--red-jpeg", required=True, type=Path, help="320x160 red JPEG from thumbnail-source"
    )
    parser.add_argument("--blue-jpeg", required=True, type=Path, help="320x160 blue JPEG")
    args = parser.parse_args()
    with ThreadingHTTPServer((args.bind, args.http_port), Feed) as http:
        http.paths = []
        http.picture = args.red_jpeg.read_bytes()
        http.blue = args.blue_jpeg.read_bytes()
        http.partial = threading.Event()
        http.resume = threading.Event()
        server = threading.Thread(target=http.serve_forever, daemon=True)
        server.start()
        with contextlib.ExitStack() as cleanup:
            cleanup.callback(server.join)
            cleanup.callback(http.shutdown)
            cleanup.callback(http.resume.set)
            port = serial.Serial(port=None, baudrate=115200, timeout=0.15)
            port.port = args.port
            port.dtr = port.rts = False
            port.open()
            cleanup.callback(port.close)
            console = Console(port)
            HardReset(port, uses_usb=True)()
            boot = media.Console(port)
            boot.wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", 45)
            boot.wait("Wi-Fi address", 45)
            boot.wait(
                rf"ui-lcd: presented screen=0 bar=0 drawer=0 apps={1 if args.standalone else 2}\b",
                15,
            )
            console.send("tap 100 120")
            console.wait(media.FACE)
            console.send("tap 254 22")
            console.wait(r"ui-lcd: presented screen=1")
            console.send("tap 120 74")
            console.wait(r"ui-lcd: presented screen=2 .*id=podcast")

            def pixel(x, y, expected):
                deadline = time.monotonic() + 12
                last = None
                while time.monotonic() < deadline:
                    console.send(f"watch {x} {y}")
                    match = console.wait(
                        rf"ui-pixel: presented x={x} y={y} rgb565=([0-9a-fA-F]{{4}})"
                    )
                    value = int(match[1], 16)
                    if value != last:
                        print(f"LCD ({x},{y}) = {value:04x}", flush=True)
                        last = value
                    if value == expected:
                        return
                    time.sleep(0.1)
                raise AssertionError(f"LCD ({x},{y}) expected {expected:04x}, last {last}")

            pixel(40, 84, 0xF800)
            pixel(40, 55, 0)
            pixel(40, 110, 0)

            def change(row):
                pixel(305, 114, 0xE75E)
                console.send("tap 150 107")
                console.wait(r"ui-touch: release x=150 y=107")
                pixel(8, row, 0xE75E)
                console.send(f"tap 150 {row}")
                console.wait(rf"ui-touch: release x=150 y={row}")

            change(130)
            assert http.partial.wait(6), http.paths
            change(170)
            http.resume.set()
            pixel(40, 84, 0x001F)
            pixel(40, 55, 0)
            pixel(40, 84, 0x001F)
            console.send("tap 22 22")
            console.wait(media.FACE)
            assert http.paths == [
                "/feed.xml",
                "/shows/list",
                "/shows/missing.jpg",
                "/shows/image",
                "/shows/red.jpg",
                "/shows/slow.jpg",
                "/shows/blue.jpg",
            ], http.paths
            print(
                "Redirected feed, missing episode image, redirected fallback image, RGB565 red and letterbox, Back passed."
            )


if __name__ == "__main__":
    main()
