"""Serve local MP3 and RSS fixtures or run both MODs in the metered Wasm3 host."""

import argparse
import http.server
import json
import os
import subprocess
import sys
import tempfile
import threading
import zlib
from functools import partial
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[4]
ROOT = FIRMWARE / "ports/esp_idf"


class MediaFiles(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/shows/current":
            self.send_response(302)
            self.send_header("Location", "../feed.xml#ignored")
            self.end_headers()
            return
        super().do_GET()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--host", help="Run host integration executable (WSL/Linux)")
    parser.add_argument(
        "--renderer",
        default=os.environ.get("STACKCHAN_MEDIA_RENDERER"),
        help="installed_mod_test built with ShapoGFX; compare four XS reference frames",
    )
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        audio = folder / "clip.mp3"
        subprocess.run(
            [
                "ffmpeg",
                "-hide_banner",
                "-loglevel",
                "error",
                "-f",
                "lavfi",
                "-i",
                "sine=frequency=440:duration=3",
                "-ar",
                "44100",
                "-c:a",
                "libmp3lame",
                "-b:a",
                "128k",
                "-write_xing",
                "0",
                str(audio),
            ],
            check=True,
        )
        server = http.server.ThreadingHTTPServer(
            (args.bind, args.port), partial(MediaFiles, directory=str(folder))
        )
        base = f"http://{args.bind}:{server.server_port}/"
        entries = []
        for n in range(1, 7):
            name = f"episode{n}.mp3"
            os.link(audio, folder / name)
            item = (
                f"<item><title>Episode {n} &amp; Guests</title><guid>#{n}</guid>"
                f'<enclosure type="audio/mpeg" url="{base}{name}"/><itunes:duration>00:03</itunes:duration></item>'
            )
            entries.extend([item, item])
        entries.insert(
            3, '<item><title>Ignored video</title><enclosure type="video/mp4" url="v.mp4"/></item>'
        )
        (folder / "feed.xml").write_text(
            '<rss version="2.0" xmlns:itunes="urn:itunes"><channel>'
            + "".join(entries)
            + "</channel></rss>",
            encoding="utf8",
        )
        # A live station must stay open during the RSS test. Keep the finite
        # Podcast clip short because its exact decoded length is asserted.
        radio = folder / "radio.mp3"
        subprocess.run(
            [
                "ffmpeg",
                "-hide_banner",
                "-loglevel",
                "error",
                "-stream_loop",
                "7",
                "-i",
                str(audio),
                "-c:a",
                "copy",
                "-write_xing",
                "0",
                str(radio),
            ],
            check=True,
        )
        for station in (
            "groovesalad",
            "dronezone",
            "deepspaceone",
            "spacestation",
            "secretagent",
            "beatblender",
            "indiepop",
        ):
            os.link(radio, folder / f"{station}-128-mp3")
        os.link(radio, folder / "mp3-128")
        for package, define, url in (
            ("podcast", "STACKCHAN_PODCAST_FEED", base + "feed.xml"),
            ("web_radio", "STACKCHAN_RADIO_FIXTURE", base),
            ("media_player", "STACKCHAN_RADIO_FIXTURE", base),
        ):
            directory = FIRMWARE / "packages/examples" / package
            configured = folder / f"{package}.cpp"
            extra = (
                f"#define STACKCHAN_PODCAST_FEED {json.dumps(base + 'shows/current')}\n"
                if package == "media_player"
                else ""
            )
            configured.write_text(
                extra
                + f'#define {define} {json.dumps(url)}\n#include "{(directory / "mod.cpp").as_posix()}"\n'
            )
            sources = [configured]
            if package != "web_radio":
                sources.append(FIRMWARE / "packages/examples/podcast/xml/yxml.c")
            output = args.output / f"{package}.scmod"
            subprocess.run(
                [sys.executable, ROOT / "tools/mod.py", "build", *sources, "-o", output], check=True
            )
        if not args.host:
            print(f"Serving {base} for packages in {args.output}", flush=True)
            server.serve_forever()
            return
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            for package in ("podcast", "web_radio", "media_player"):
                wasm = folder / f"{package}.wasm"
                wasm.write_bytes((args.output / f"{package}.scmod").read_bytes()[20:])
                for locale in ("en", "ja") if package != "web_radio" else ("en",):
                    env = os.environ.copy()
                    env["STACKCHAN_MEDIA_LOCALE"] = locale
                    if args.renderer:
                        env["STACKCHAN_MEDIA_FRAMES"] = str(folder)
                    subprocess.run(
                        [args.host, wasm, str(server.server_port), package],
                        check=True,
                        timeout=60,
                        env=env,
                    )
                    if package != "web_radio" and args.renderer:
                        compare_frames(args.renderer, folder, locale, package == "podcast")
            rss = folder / "feed.xml"
            rss.write_text(
                rss.read_text()
                .replace("<channel>", "<channel><itunes:image href='cover.jpg'/>")
                .replace("<guid>#1</guid>", "<guid>#1</guid><itunes:image href='first.jpg'/>")
                .replace("<guid>#2</guid>", "<guid>#2</guid><media:thumbnail url='second.jpg'/>")
            )
            for package, case in (
                ("podcast", "podcast_artwork"),
                ("media_player", "media_artwork"),
            ):
                subprocess.run(
                    [args.host, folder / f"{package}.wasm", str(server.server_port), case],
                    check=True,
                    timeout=60,
                )
            verify_rss_limits(args.host, folder, server.server_port)
        finally:
            server.shutdown()
            server.server_close()
            worker.join()


def verify_rss_limits(host, folder, port):
    start = '<rss version="2.0" xmlns:itunes="urn:itunes"><channel>'
    end = "</channel></rss>"

    def reference(length, suffix, dot_segments=80):
        # Dot segments and percent escapes exercise normalization near the URL limits.
        prefix = "https://example.test/" + "a/%2e%2e/" * dot_segments
        return prefix + "x" * (length - len(prefix) - len(suffix)) + suffix

    # Select the longest legal normalized artwork URL. The remaining episodes
    # fill the artwork pool and compare URLs with long common prefixes.
    artwork_base = "https://example.test/" + "x" * 2022
    entries = []
    for i in range(21):
        audio = reference(1023, f"{i:02d}.mp3", dot_segments=80 if i else 0)
        artwork = artwork_base + f"{i:04d}"
        entries.append(
            f"<item><title>Long URL episode {i}</title>"
            f'<enclosure url="{audio}"/><itunes:image href="{artwork}"/></item>'
        )
    # An enclosure which overflows its field is skipped. An invalid image URL
    # must not prevent a later valid item or the channel fallback from loading.
    ignored = (
        f'<item><enclosure url="{reference(1024, ".mp3")}"/></item>'
        '<item><enclosure url="relative.mp3"/><itunes:image href="file:///bad"/></item>'
    )
    channel_art = '<itunes:image href="./fallback.jpg"/>'
    good = start + channel_art + entries[0] + ignored + "".join(entries[1:]) + end
    # Use the exact feed-size limit and one byte beyond it.
    good = good.replace(end, " " * (256 * 1024 - len(good)) + end)
    rss = folder / "feed.xml"
    for document, case in (
        (good, "podcast_rss_limit"),
        (good + " ", "podcast_rss_error"),
        (start + entries[0] + "</rss>", "podcast_rss_error"),
        (start + entries[0], "podcast_rss_error"),
    ):
        rss.write_text(document, encoding="utf-8")
        subprocess.run([host, folder / "podcast.wasm", str(port), case], check=True, timeout=30)


def compare_frames(renderer, folder, locale, podcast_only=False):
    # Piu createPodcastView / createRadioView, original application content area of 320 x 196.
    reference = {
        "en": (0xC6238B50, 0xA92670A3, 0x777A7948, 0x43950E35),
        "ja": (0x8412FDA0, 0x6A237C44, 0x3180332D, 0x687A41A5),
    }
    for name, expected in zip(
        ("radio", "stations", "podcast", "episodes"), reference[locale], strict=True
    ):
        if podcast_only and name in ("radio", "stations"):
            continue
        image = folder / (name + ".rgb565")
        subprocess.run(
            [renderer, "--settings-frame", folder / (name + ".nodes"), locale, image], check=True
        )
        data = image.read_bytes()
        assert len(data) == 320 * 240 * 2
        crc = zlib.crc32(data[320 * 44 * 2 :])
        assert crc == expected, f"{locale} {name}: {crc:08x} != XS {expected:08x}"


if __name__ == "__main__":
    main()
