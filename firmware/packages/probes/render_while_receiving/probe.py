"""Build the display/network test MOD or serve its paced TCP stream."""
import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import statistics
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "ports/esp_idf"
BLOCK = 4096
BLOCKS = 60


def build(args):
    origin = args.origin.rstrip("/")
    url = urlsplit(origin)
    if (url.scheme not in ("http", "https") or not url.hostname or url.username or url.password
            or url.path or url.query or url.fragment or not origin.isascii() or len(origin) > 2000):
        raise ValueError("origin must be an ASCII HTTP(S) origin such as http://192.168.1.20:4242")
    with tempfile.TemporaryDirectory() as temp:
        config = Path(temp) / "endpoints.cpp"
        config.write_text(
            '#include "stackchan/mod.hpp"\nnamespace probe {\n'
            + f'extern const stackchan::Text streamUrl = {json.dumps(origin + "/stream")};\n'
            + f'extern const stackchan::Text reportUrl = {json.dumps(origin + "/report")};\n'
            + '}\n', encoding="ascii")
        cmd = [sys.executable, ROOT / "tools/mod.py", "build", HERE / "mod.cpp", config, "-o", args.output]
        if args.compiler:
            cmd.extend(["--compiler", args.compiler])
        if args.linker:
            cmd.extend(["--linker", args.linker])
        subprocess.run(cmd, check=True)


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(10)

    def do_GET(self):
        if self.path != "/stream":
            self.send_error(404)
            return
        data = os.urandom(BLOCK * BLOCKS)
        self.server.expected = (len(data), zlib.crc32(data))
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        for offset in range(0, len(data), BLOCK):
            self.wfile.write(data[offset:offset + BLOCK])
            self.wfile.flush()
            if offset + BLOCK < len(data):
                time.sleep(0.025)

    def do_POST(self):
        if self.path != "/report" or self.headers.get("Content-Length") != "88":
            self.send_error(400)
            return
        body = self.rfile.read(88)
        if len(body) != 88:
            self.send_error(400)
            return
        count, checksum = struct.unpack_from("<II", body)
        valid = self.server.expected == (count, checksum)
        self.server.expected = None
        row = {"trial": len(self.server.samples) + 1, "bytes": count, "crc32": f"{checksum:08x}"}
        for i, name in enumerate(("idle", "stream")):
            _, frames, elapsed, first, last, gap = struct.unpack_from("<IIQQQQ", body, 8 + i * 40)
            intervals = frames - 1
            span = last - first
            valid &= intervals > 0 and 0 <= first < last <= elapsed and 0 < gap <= span <= gap * intervals
            row[name] = {"frames": frames, "window_us": elapsed, "first_us": first, "last_us": last,
                         "max_gap_us": gap, "fps": round(intervals * 1_000_000 / span, 3) if span > 0 else None}
        if valid:
            self.server.samples.append(row)
        finished = not valid or len(self.server.samples) >= self.server.runs
        if finished:
            self.server.verdict = valid
        self.send_response((204 if finished else 202) if valid else 422)
        self.send_header("Content-Length", "0")
        self.end_headers()
        print(json.dumps(row), flush=True)


def summarize(samples):
    result = {}
    for name in ("idle", "stream"):
        values = [s[name] for s in samples]
        frames = sum(v["frames"] for v in values)
        total_us = sum(v["last_us"] - v["first_us"] for v in values)
        rates = [(v["frames"] - 1) * 1_000_000 / (v["last_us"] - v["first_us"]) for v in values]
        result[name] = {"frames": frames, "intervals": frames - len(values), "span_us": total_us,
                        "weighted_fps": round((frames - len(values)) * 1_000_000 / total_us, 3),
                        "median_fps": round(statistics.median(rates), 3),
                        "range_fps": [round(min(rates), 3),round(max(rates), 3)],
                        "max_gap_us": max(v["max_gap_us"] for v in values)}
    return {"runs": len(samples), **result}

def serve(args):
    with HTTPServer((args.bind, args.port), Handler) as server:
        server.expected = None
        server.verdict = None
        server.runs = args.runs
        server.samples = []
        server.timeout = 1
        print(f"Listening at {args.bind}:{server.server_port}. The CoreS3 starts on connection. Tap to retry.", flush=True)
        deadline = time.monotonic() + args.timeout
        while server.verdict is None and time.monotonic() < deadline:
            server.handle_request()
        if server.verdict is not True:
            sys.exit("No matching payload and display timing report received.")
        print(json.dumps(summarize(server.samples)), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(required=True)
    compile_mod = actions.add_parser("build")
    compile_mod.add_argument("--origin", required=True, help="Address the CoreS3 can reach, including the port")
    compile_mod.add_argument("-o", "--output", type=Path, required=True)
    compile_mod.add_argument("--compiler")
    compile_mod.add_argument("--linker")
    compile_mod.set_defaults(run=build)
    verifier = actions.add_parser("serve")
    verifier.add_argument("--bind", default="127.0.0.1", help="LAN interface address to accept the CoreS3 connection")
    verifier.add_argument("--port", type=int, default=4242)
    verifier.add_argument("--runs", type=int, choices=range(1,101), metavar="1..100", default=1)
    verifier.add_argument("--timeout", type=float, default=300)
    verifier.set_defaults(run=serve)
    args = parser.parse_args()
    args.run(args)
