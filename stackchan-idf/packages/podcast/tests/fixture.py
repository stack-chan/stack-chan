"""Serve local MP3 and RSS fixtures or run both MODs in the metered Wasm3 host."""
import argparse
from functools import partial
import http.server
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[3]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--host", help="Run host integration executable (WSL/Linux)")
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
        server = http.server.ThreadingHTTPServer((args.bind, args.port),
            partial(http.server.SimpleHTTPRequestHandler, directory=str(folder)))
        base = f"http://{args.bind}:{server.server_port}/"
        entries = []
        for n in range(1, 7):
            name = f"episode{n}.mp3"
            os.link(audio, folder / name)
            item = (f'<item><title>Episode {n} &amp; Guests</title><guid>#{n}</guid>'
                    f'<enclosure type="audio/mpeg" url="{base}{name}"/><itunes:duration>00:03</itunes:duration></item>')
            entries.extend([item, item])
        entries.insert(3, '<item><title>Ignored video</title><enclosure type="video/mp4" url="v.mp4"/></item>')
        (folder / "feed.xml").write_text('<rss version="2.0" xmlns:itunes="urn:itunes"><channel>' +
                                        "".join(entries) + '</channel></rss>', encoding="utf8")
        for station in ("groovesalad", "dronezone", "deepspaceone", "spacestation", "secretagent", "beatblender", "indiepop"):
            os.link(audio, folder / f"{station}-128-mp3")
        os.link(audio, folder / "mp3-128")
        for package, define, url in (
            ("podcast", "STACKCHAN_PODCAST_FEED", base + "feed.xml"),
            ("web_radio", "STACKCHAN_RADIO_FIXTURE", base),
            ("media_player", "STACKCHAN_RADIO_FIXTURE", base),
        ):
            directory = ROOT / "packages" / package
            configured = folder / f"{package}.cpp"
            extra = (
                f"#define STACKCHAN_PODCAST_FEED {json.dumps(base + 'feed.xml')}\n"
                if package == "media_player"
                else ""
            )
            configured.write_text(
                extra
                + f'#define {define} {json.dumps(url)}\n#include "{(directory / "mod.cpp").as_posix()}"\n'
            )
            sources = [configured]
            if package != "web_radio":
                sources.append(ROOT / "packages/podcast/xml/yxml.c")
            output = args.output / f"{package}.scmod"
            subprocess.run([sys.executable, ROOT/"tools/mod.py","build", *sources, "-o",output],check=True)
        if not args.host:
            print(f"Serving {base} for packages in {args.output}", flush=True)
            server.serve_forever()
            return
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            for package in ("podcast", "web_radio", "media_player"):
                wasm = folder / f"{package}.wasm"
                wasm.write_bytes((args.output/f"{package}.scmod").read_bytes()[20:])
                subprocess.run([args.host, wasm, str(server.server_port), package], check=True, timeout=60)
        finally:
            server.shutdown()
            server.server_close()
            worker.join()

if __name__ == "__main__":
    main()
