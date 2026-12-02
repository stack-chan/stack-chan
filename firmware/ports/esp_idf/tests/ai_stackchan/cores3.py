"""Drive two face-button conversations through a local Responses-compatible fixture."""

import argparse
import base64
import io
import ipaddress
import json
import math
import ssl
import struct
import sys
import threading
import time
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import serial
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hil"))
from default_behavior_cores3 import Drawer, startup


def message(text):
    return {
        "id": "msg",
        "type": "message",
        "role": "assistant",
        "phase": "final_answer",
        "content": [{"type": "output_text", "text": text}],
    }


class Provider(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def respond(self, body, kind):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        state = self.server
        try:
            assert self.headers["Authorization"] == "Bearer fixture"
            n = int(self.headers["Content-Length"])
            assert 0 < n <= 220000
            body = self.rfile.read(n)
            if self.path == "/v1/audio/transcriptions":
                start = body.index(b"RIFF")
                with wave.open(io.BytesIO(body[start:]), "rb") as wav:
                    frames = wav.getnframes()
                    assert wav.getparams()[:3] == (1, 2, 16000) and frames > 0
                    assert len(wav.readframes(frames)) == 2 * frames
                state.turns += 1
                print(
                    f"Whisper multipart turn={state.turns} mic_frames={frames}",
                    flush=True,
                )
                self.respond(
                    json.dumps({"text": f"質問{state.turns}"}).encode(),
                    "application/json",
                )
            elif self.path == "/v1/responses":
                req = json.loads(body)
                assert req["model"] == "fixture-model"
                if "tools" not in req:
                    image = req["input"][0]["content"][1]["image_url"]
                    prefix = "data:image/jpeg;base64,"
                    assert image.startswith(prefix)
                    jpeg = base64.b64decode(image[len(prefix) :], validate=True)
                    assert (
                        jpeg.startswith(b"\xff\xd8")
                        and jpeg.endswith(b"\xff\xd9")
                        and len(jpeg) > 100
                    )
                    assert jpeg_dimensions(jpeg) == (176, 144)
                    print(
                        f"observe width=176 height=144 jpeg_bytes={len(jpeg)}",
                        flush=True,
                    )
                    state.observed += 1
                    output = [message("見えたよ")]
                elif req["input"][-1]["type"] == "function_call_output":
                    results = [
                        json.loads(x["output"])
                        for x in req["input"]
                        if x["type"] == "function_call_output"
                    ]
                    assert results[-2] == {"emotion": "HAPPY"}
                    assert results[-1]["text"] == "見えたよ" and isinstance(
                        results[-1]["capturedAtMs"], int
                    )
                    output = [message("返事1")]
                elif state.turns == 1:
                    assert {x["name"] for x in req["tools"]} == {
                        "set_emotion",
                        "observe",
                    }
                    output = [
                        {
                            "type": "function_call",
                            "id": "f1",
                            "call_id": "c1",
                            "name": "set_emotion",
                            "arguments": '{"emotion":"HAPPY"}',
                        },
                        {
                            "type": "function_call",
                            "id": "f2",
                            "call_id": "c2",
                            "name": "observe",
                            "arguments": '{"question":"なにが見える？"}',
                        },
                    ]
                else:
                    texts = [
                        p.get("text")
                        for item in req["input"]
                        if item["type"] == "message"
                        for p in item["content"]
                    ]
                    assert texts == ["質問1", "返事1", "質問2"], texts
                    output = [message("返事2")]
                response = {
                    "type": "response.completed",
                    "response": {"id": "r", "status": "completed", "output": output},
                }
                self.respond(
                    ("data: " + json.dumps(response) + "\n\n").encode(),
                    "text/event-stream",
                )
            else:
                assert self.path == "/v1/audio/speech"
                phrase = json.loads(body)
                assert (
                    phrase["input"] == f"返事{state.turns}"
                    and phrase["response_format"] == "pcm"
                )
                pcm = struct.pack(
                    "<24000h",
                    *(
                        round(1800 * math.sin(i * math.tau * 440 / 24000))
                        for i in range(24000)
                    ),
                )
                self.respond(pcm, "application/octet-stream")
                state.speech += 1
                print(
                    f"Speech turn={state.turns} sent_frames=24000 rate=24000",
                    flush=True,
                )
        except (
            AssertionError,
            EOFError,
            IndexError,
            KeyError,
            OSError,
            TypeError,
            ValueError,
            wave.Error,
        ) as exc:
            state.error = exc
            self.send_error(500)


def jpeg_dimensions(jpeg):
    pos = 2
    while pos + 4 <= len(jpeg) and jpeg[pos] == 0xFF:
        marker = jpeg[pos + 1]
        if marker == 0xFF:
            pos += 1
            continue
        length = int.from_bytes(jpeg[pos + 2 : pos + 4], "big")
        if length < 2 or pos + 2 + length > len(jpeg):
            break
        if marker in (0xC0, 0xC1, 0xC2):
            height, width = struct.unpack_from(">HH", jpeg, pos + 5)
            return width, height
        if marker == 0xDA:
            break
        pos += 2 + length
    raise ValueError("JPEG frame dimensions unavailable")


def run(args):
    with ThreadingHTTPServer((str(args.bind), args.http_port), Provider) as fixture:
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(
            args.certificates / "server.pem", args.certificates / "server-key.pem"
        )
        fixture.socket = tls.wrap_socket(fixture.socket, server_side=True)
        fixture.turns = fixture.speech = fixture.observed = 0
        fixture.error = None
        thread = threading.Thread(target=fixture.serve_forever, daemon=True)
        thread.start()
        try:
            with serial.Serial(port=None, baudrate=115200, timeout=0.15) as port:
                port.port = args.port
                port.rts = port.dtr = False
                port.open()
                c = Drawer(port)
                HardReset(port, uses_usb=True)()
                startup(port)
                for turn in (1, 2):
                    c.send("down 120 188")
                    deadline = time.monotonic() + 8
                    while time.monotonic() < deadline:
                        c.send("proof 0 0")
                        c.wait(r"ui-button: crc=431a5f2d pixels=5760 pressed=1")
                        if (
                            int(c.wait(r"ui-proof: crc=[0-9a-f]+ emotion=(\d+)")[1])
                            == 3
                        ):
                            break
                        time.sleep(0.12)
                    else:
                        raise AssertionError("PTT press did not open the microphone")
                    time.sleep(0.6)
                    c.send("up 120 188")
                    deadline = time.monotonic() + 45
                    while time.monotonic() < deadline:
                        if fixture.error:
                            raise RuntimeError(
                                "Provider fixture rejected the request"
                            ) from fixture.error
                        c.send("proof 0 0")
                        c.wait(r"ui-button: crc=2371fd37 pixels=5760 pressed=0")
                        proof = c.wait(r"ui-proof: crc=[0-9a-f]+ emotion=(\d+)")
                        if fixture.speech == turn and int(proof[1]) == 0:
                            break
                        time.sleep(0.15)
                    else:
                        raise AssertionError(
                            f"Turn {turn} did not drain; received {fixture.turns} captures, {fixture.speech} syntheses"
                        )
                assert fixture.observed == 1
                c.open()
                c.send("tap 280 22")
                released = c.wait(
                    r"voice-render: .*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
                    15,
                )
                submitted, output, peak, underruns = map(int, released.groups())
                assert submitted == 48000 and abs(output - 96000) <= 512 and peak > 0
                assert underruns == 0, released[0]
                print(
                    f"PASS two turns, camera tool, retained history and neutral; submitted={released[1]} output={released[2]} peak={released[3]} underruns={released[4]}",
                    flush=True,
                )
        finally:
            fixture.shutdown()
            thread.join()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    parser.add_argument("--http-port", type=int, default=18752)
    parser.add_argument("--certificates", required=True, type=Path)
    parser.add_argument("--port", required=True)
    run(parser.parse_args())
