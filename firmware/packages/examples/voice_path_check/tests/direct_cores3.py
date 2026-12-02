"""Build or exercise direct provider MODs against a private HTTPS peer."""

import argparse
import io
import ipaddress
import json
import math
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from controls import choose

PACKAGE = Path(__file__).resolve().parents[1]


def build(a):
    origin = f"https://{a.bind}:{a.http_port}/v1"
    config = {
        "route": "cascade",
        "llm": {
            "kind": a.kind,
            "apiKey": "fixture-model",
            "model": "fixture-model",
            "endpoint": origin + ("/responses" if a.kind == "responses" else "/chat/completions"),
        },
        "speech": {
            "apiKey": "fixture-speech",
            "sttEndpoint": origin + "/audio/transcriptions",
            "ttsEndpoint": origin + "/audio/speech",
        },
    }
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "config.json"
        path.write_text(json.dumps(config), encoding="utf8")
        subprocess.run([sys.executable, PACKAGE / "build.py", path, "-o", a.build], check=True)


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        s = self.server
        try:
            model = self.path in ("/v1/responses", "/v1/chat/completions")
            expected = "fixture-model" if model else "fixture-speech"
            assert self.headers["Authorization"] == "Bearer " + expected
            n = int(self.headers["Content-Length"])
            assert 0 < n <= 220000
            body = self.rfile.read(n)
            if self.path == "/v1/audio/transcriptions":
                with wave.open(io.BytesIO(body[body.index(b"RIFF") :]), "rb") as mic:
                    assert mic.getparams()[:3] == (1, 2, 16000)
                    frames = mic.getnframes()
                    assert 3200 <= frames <= 96000 and len(mic.readframes(frames)) == frames * 2
                s.captures.append(frames)
                print(f"Whisper turn={len(s.captures)} frames={frames}", flush=True)
                out = json.dumps({"text": f"question {len(s.captures)}"}).encode()
                kind = "application/json"
            elif model:
                turn = len(s.captures)
                req = json.loads(body)
                assert req["model"] == "fixture-model" and req["stream"]
                wanted = ["question 1"] if turn == 1 else ["question 1", "reply 1", "question 2"]
                if s.kind == "chat":
                    assert self.path == "/v1/chat/completions"
                    msgs = req["messages"]
                    assert msgs[0]["role"] == "system"
                    parts = [m["content"] for m in msgs[1:]]
                    events = [
                        {
                            "choices": [
                                {"delta": {"content": f"reply {turn}"}, "finish_reason": "stop"}
                            ]
                        }
                    ]
                else:
                    assert self.path == "/v1/responses"
                    parts = [m["content"] for m in req["input"] if m["type"] == "message"]
                    item = {
                        "id": "msg",
                        "type": "message",
                        "role": "assistant",
                        "phase": "final_answer",
                        "content": [{"type": "output_text", "text": f"reply {turn}"}],
                    }
                    events = [
                        {
                            "type": "response.completed",
                            "response": {"id": "r", "status": "completed", "output": [item]},
                        }
                    ]
                assert [p if isinstance(p, str) else p[0]["text"] for p in parts] == wanted
                out = "".join("data: " + json.dumps(e) + "\n\n" for e in events).encode()
                if s.kind == "chat":
                    out += b"data: [DONE]\n\n"
                kind = "text/event-stream"
            else:
                assert self.path == "/v1/audio/speech"
                speech = json.loads(body)
                assert (
                    speech["input"] == f"reply {len(s.captures)}"
                    and speech["response_format"] == "pcm"
                )
                out = struct.pack(
                    "<24000h",
                    *(round(2200 * math.sin(i * math.tau * 440 / 24000)) for i in range(24000)),
                )
                kind = "application/octet-stream"
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            self.wfile.write(out)
            if self.path == "/v1/audio/speech":
                s.played.set()
                print(f"Speech turn={len(s.captures)} sent_frames=24000", flush=True)
        except (AssertionError, ValueError, OSError, KeyError, IndexError, wave.Error) as error:
            s.failure = type(error).__name__
            self.send_error(500)
            s.played.set()


def exercise(a):
    import serial

    sys.path.insert(0, str(PACKAGE.parents[2] / "ports/esp_idf/tests/hil"))
    from default_behavior_cores3 import Drawer

    with ThreadingHTTPServer((str(a.bind), a.http_port), Fixture) as server:
        cert = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        cert.load_cert_chain(a.certificates / "server.pem", a.certificates / "server-key.pem")
        server.socket = cert.wrap_socket(server.socket, server_side=True)
        server.kind, server.failure, server.captures, server.played = (
            a.kind,
            None,
            [],
            threading.Event(),
        )
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
                uart.port = a.port
                uart.rts = uart.dtr = False
                uart.open()
                console = Drawer(uart)
                console.send("proof 0 0")
                console.wait(r"ui-proof: crc=[0-9a-f]+", 15)

                choose(console, 1)
                time.sleep(2)
                for turn in (1, 2):
                    server.played.clear()
                    choose(console, 3)
                    time.sleep(0.8)
                    choose(console, 3)
                    if not server.played.wait(30) or server.failure:
                        raise RuntimeError(f"Turn {turn}: provider {server.failure or 'timeout'}")
                    time.sleep(2)
                choose(console, 2)
                result = console.wait(
                    r"voice-render: .*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)", 10
                )
                frames, played, peak, gaps = map(int, result.groups())
                assert frames == 48000 and abs(played - 96000) <= 512 and peak > 0 and gaps == 0
                print(
                    f"{a.kind}: mic={server.captures} submitted={frames} output={played} peak={peak} underruns={gaps}"
                )
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    p.add_argument("--http-port", type=int, default=18752)
    p.add_argument("--kind", required=True, choices=("responses", "chat"))
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument("--build", type=Path)
    group.add_argument("--port")
    p.add_argument("--certificates", type=Path)
    a = p.parse_args()
    if not any(
        a.bind in ipaddress.ip_network(net)
        for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "127.0.0.0/8")
    ):
        p.error("the fixture requires a private IPv4 address")
    if a.port and not a.certificates:
        p.error("--certificates is required to exercise the device")
    build(a) if a.build else exercise(a)
