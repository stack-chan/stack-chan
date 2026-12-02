"""Serve two conversational Responses/Speech fixtures on a private TLS listener."""

import argparse
import ipaddress
import json
import math
import ssl
import struct
from http.server import BaseHTTPRequestHandler, HTTPServer


def message(turn):
    return {
        "id": f"msg-{turn}",
        "type": "message",
        "role": "assistant",
        "phase": "final_answer",
        "content": [{"type": "output_text", "text": "Hello!" if turn == 1 else "You said hello."}],
    }


REASON = {"type": "reasoning", "id": "rs-1", "summary": []}


class Provider(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def send_body(self, status, kind, body):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        state = self.server
        try:
            if self.headers.get("Authorization") != "Bearer fixture":
                raise ValueError("Unexpected fixture credential")
            count = int(self.headers["Content-Length"])
            if count < 1 or count > 68000:
                raise ValueError("Invalid body length")
            body = json.loads(self.rfile.read(count))
            turn = state.speech + 1
            if self.path == "/v1/responses":
                assert turn == state.models + 1 and turn <= 2
                assert body["model"] == state.model
                assert body["instructions"] == "Reply in one short sentence."
                assert body["store"] is False and body["stream"] is True
                assert "previous_response_id" not in body and "tools" not in body
                items = body["input"]
                assert items[0]["role"] == "user" and items[0]["content"][0]["text"] == "Hello."
                if turn == 1:
                    assert len(items) == 1
                else:
                    assert len(items) == 4 and items[1:3] == [REASON, message(1)]
                    assert (
                        items[3]["role"] == "user"
                        and items[3]["content"][0]["text"] == "What did I just say?"
                    )
                output = ([REASON] if turn == 1 else []) + [message(turn)]
                event = {
                    "type": "response.completed",
                    "response": {"id": "r", "status": "completed", "output": output},
                }
                payload = ("data: " + json.dumps(event) + "\n\n").encode()
                self.send_body(200, "text/event-stream", payload)
                state.models += 1
                print(f"Responses turn={turn} history_items={len(items)}", flush=True)
            elif self.path == "/v1/audio/speech":
                assert turn == state.models and body == {
                    "model": "tts-1",
                    "voice": "alloy",
                    "response_format": "pcm",
                    "input": message(turn)["content"][0]["text"],
                }
                rate = 24000
                pcm = struct.pack(
                    "<24000h",
                    *(round(1800 * math.sin(i * math.tau * 440 / rate)) for i in range(rate)),
                )
                self.send_body(200, "application/octet-stream", pcm)
                state.speech += 1
                print(f"Speech turn={turn} frames={rate} rate={rate}", flush=True)
            else:
                raise ValueError("Unexpected endpoint")
        except (AssertionError, OSError, TypeError, KeyError, IndexError, ValueError) as exc:
            state.error = type(exc).__name__
            self.send_error(400)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    ap.add_argument("--port", type=int, default=18542)
    ap.add_argument("--cert", required=True)
    ap.add_argument("--key", required=True)
    ap.add_argument("--model", default="fixture-model")
    args = ap.parse_args()
    if not any(
        args.bind in ipaddress.ip_network(n)
        for n in ("127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    ):
        ap.error("Use a loopback or private network address")
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(args.cert, args.key)
    with HTTPServer((str(args.bind), args.port), Provider) as server:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        server.model = args.model
        server.speech = server.models = 0
        server.error = ""
        print("Listening", flush=True)
        while server.speech < 2 and not server.error:
            server.handle_request()
        if server.error:
            raise RuntimeError(server.error)


if __name__ == "__main__":
    main()
