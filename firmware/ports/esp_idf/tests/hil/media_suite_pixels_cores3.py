"""Build a localized media-suite test MOD or compare its CoreS3 panels to original XS frames."""

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import podcast_radio_cores3 as media
import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

EXPECTED = {
    "en": (0xC6238B50, 0xA92670A3, 0x777A7948, 0x43950E35),
    "ja": (0x8412FDA0, 0x6A237C44, 0x3180332D, 0x687A41A5),
}


def prepare(args, origin):
    media.prepare(args.output, origin, args.compiler)
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "media.cpp"
        source.write_text(
            '#include "stackchan/mod.hpp"\n#undef STACKCHAN_MOD\n'
            "#define STACKCHAN_MOD(definition) "
            'extern "C" int32_t stackchan_abi_version() { return 1; } '
            'extern "C" int32_t stackchan_event(uint32_t event) { '
            f'if (event == SC_CONTEXT_CREATED) {{ char locale[] = "{args.locale}"; '
            "if (stackchan_call(SC_LOCALE_SET, locale, 2) != SC_OK) return SC_INVALID; } "
            "return stackchan::dispatch(definition, event); }\n"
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
                args.output / f"media-{args.locale}.scmod",
            ],
            check=True,
        )


def check(args, origin):
    with (
        media.serving((args.bind, args.http_port), args.output, origin) as feed,
        serial.Serial(port=None, baudrate=115200, timeout=0.15) as port,
    ):
        feed.rss = (
            '<rss version="2.0" xmlns:itunes="urn:itunes"><channel>'
            + "".join(
                f"<item><title>Episode {i} &amp; Guests</title><guid>#{i}</guid>"
                f'<enclosure type="audio/mpeg" url="{origin}{media.TRACK}"/>'
                "<itunes:duration>00:03</itunes:duration></item>"
                for i in range(1, 7)
            )
            + "</channel></rss>"
        ).encode()
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        c = Console(port)
        HardReset(port, uses_usb=True)()
        c.wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", 45)
        c.wait("Wi-Fi address", 45)
        c.wait(r"ui-lcd: presented screen=0 bar=0 drawer=0 apps=2", 15)

        def tap(x, y, shown=None):
            c.send(f"tap {x} {y}")
            c.wait(shown or rf"ui-touch: release x={x} y={y}")

        def screen(index):
            _, crc = c.stable(
                lambda value: value == EXPECTED[args.locale][index], timeout_ms=14_000
            )
            print(
                args.locale,
                ("radio", "stations", "podcast", "episodes")[index],
                f"{crc:08x}",
                flush=True,
            )

        def launch(y):
            tap(254, 22, r"ui-lcd: presented screen=1")
            tap(120, y, r"ui-lcd: presented screen=2")

        def paginate(index):
            tap(240, 215)
            c.pixel(110, 214, 0xE75E)
            tap(137, 215)
            screen(index)

        tap(100, 120, media.FACE)
        launch(112)
        screen(0)
        tap(80, 80)
        screen(1)
        paginate(1)
        tap(36, 215)
        screen(0)
        tap(22, 22, media.FACE)
        launch(74)
        feed.progress("/feed.xml", minimum=len(feed.rss))
        screen(2)
        tap(150, 107)
        screen(3)
        paginate(3)
        tap(48, 91)
        screen(2)
        tap(22, 22, media.FACE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("prepare", "check"))
    parser.add_argument("--locale", required=True, choices=tuple(EXPECTED))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bind", required=True)
    parser.add_argument("--http-port", type=int, default=8517)
    parser.add_argument("--port", default="COM12")
    parser.add_argument("--compiler")
    args = parser.parse_args()
    origin = f"http://{args.bind}:{args.http_port}"
    if args.action == "prepare":
        prepare(args, origin)
    else:
        check(args, origin)
