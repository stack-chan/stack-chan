"""Exercise the board over the local LAN. The fixture build uses a credential-free local provider."""

import argparse
import ipaddress
import json
import os
import struct
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from http.client import HTTPConnection
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlencode

ROOT = Path(__file__).resolve().parents[2]
PHRASE = "今日は晴れです。テストします。"


def lan(value):
    address = ipaddress.IPv4Address(value)
    if not any(
        address in ipaddress.ip_network(net)
        for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    ):
        raise argparse.ArgumentTypeError("Use the board or PC's private LAN IPv4 address")
    return str(address)


def url(bind):
    return f"http://{bind}:8517/responses"


def build(bind, output):
    source = (ROOT.parents[1] / "packages/examples/ai_stackchan_api/mod.cpp").as_posix()
    with tempfile.TemporaryDirectory() as temp:
        wrapper = Path(temp) / "fixture.cpp"
        wrapper.write_text(
            f'#define STACKCHAN_AI_LAN_FIXTURE "{url(bind)}"\n#include "{source}"\n',
            encoding="utf-8",
        )
        subprocess.run(
            [sys.executable, str(ROOT / "tools/mod.py"), "build", str(wrapper), "-o", str(output)],
            check=True,
        )


def http(board, method, path, body=None, headers=None, binary=False):
    client = HTTPConnection(board, 8080, timeout=30)
    try:
        client.request(method, path, body=body, headers=headers or {})
        response = client.getresponse()
        body = response.read()
        return response.status, body if binary else body.decode()
    finally:
        client.close()


def form(board, path, **fields):
    return http(
        board,
        "POST",
        path,
        urlencode(fields),
        {"Content-Type": "application/x-www-form-urlencoded"},
    )


def mcp(board):
    token = os.environ["STACKCHAN_MCP_TOKEN"]

    def rpc(method, params, auth=True):
        packet = json.dumps(dict(jsonrpc="2.0", id=1, method=method, params=params)).encode()
        headers = {"Content-Type": "application/json"}
        if auth:
            headers["Authorization"] = "Bearer " + token
        status, data = http(board, "POST", "/mcp", packet, headers)
        return status, json.loads(data)

    assert http(board, "GET", "/health") == (200, '{"status":"ok"}')
    assert rpc("tools/list", {}, False)[0] == 401
    assert rpc("initialize", {})[1]["result"]["protocolVersion"] == "2024-11-05"
    names = [tool["name"] for tool in rpc("tools/list", {})[1]["result"]["tools"]]
    assert names == ["set_emotion", "say_message"]

    def tool(name, args):
        return rpc("tools/call", {"name": name, "arguments": args})[1]["result"]["content"][0][
            "text"
        ]

    assert tool("set_emotion", {"emotion": "happy"}) == "Robot emotion changed to: HAPPY"
    assert tool("say_message", {"message": PHRASE}) == f'Robot said: "{PHRASE}"'
    print("MCP health, auth, initialization, tools and mixed Japanese speech passed")


def ai(board):
    assert http(board, "GET", "/") == (200, "Hello! Stach-chan web server.")
    for path in ("/apikey", "/apikey_set", "/role_get", "/setting"):
        assert http(board, "GET", path)[0] == 501
    for path in ("/role_set", "/setting"):
        assert form(board, path)[0] == 501
    assert http(board, "GET", "/face") == (200, "OK")
    assert form(board, "/face", expression="1") == (200, "OK")
    assert form(board, "/speech", say=PHRASE) == (200, "OK")
    print("AI HTTP routes, expression and mixed Japanese speech passed")


def concurrent(board, bind):
    if http(board, "GET", "/__fixture") != (200, url(bind)):
        raise RuntimeError("Install the matching LAN fixture MOD first")
    entered, release = threading.Event(), threading.Event()
    hits = []
    failure = False

    class Provider(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_POST(self):
            if (
                self.client_address[0] != board
                or self.path != "/responses"
                or self.headers.get("Authorization")
            ):
                self.send_error(403)
                return
            count = int(self.headers.get("Content-Length", 0))
            if not 0 < count <= 16384:
                self.send_error(400)
                return
            packet = json.loads(self.rfile.read(count))
            assert packet["stream"] is True and packet["store"] is False
            assert "previous_response_id" not in packet and packet["tools"] == []
            assert packet["max_output_tokens"] == 1024
            items = packet["input"]
            roles = [item["role"] for item in items]
            expected = (
                ["user"],
                ["user", "assistant", "user"],
                ["user", "assistant", "user", "user"],
                ["user", "assistant", "user", "user", "user"],
            )
            assert roles == expected[len(hits)], (roles, expected[len(hits)])
            assert [i["content"][0]["text"] for i in items if i["role"] == "assistant"] == (
                [PHRASE] if hits else []
            )
            print(
                "SSE POST",
                len(hits) + 1,
                "stream=true store=false roles=" + ",".join(roles),
                flush=True,
            )
            hits.append(items[-1]["content"][0]["text"])
            entered.set()
            if not release.wait(10) or failure == "503":
                self.send_error(503)
                return
            response = {
                "id": "local",
                "status": "completed",
                "output": [
                    {
                        "id": "message",
                        "type": "message",
                        "role": "assistant",
                        "content": [{"type": "output_text", "text": PHRASE}],
                    }
                ],
            }
            if failure == "model":
                response = {
                    "id": "failed",
                    "status": "failed",
                    "error": {"message": "fixture model failed"},
                }
            kind = "response.failed" if failure == "model" else "response.completed"
            data = (
                "data: "
                + json.dumps({"type": kind, "response": response}, ensure_ascii=False)
                + "\r\n\r\n"
            ).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    with ThreadingHTTPServer((bind, 8517), Provider) as server, ThreadPoolExecutor(2) as pool:
        serving = threading.Thread(target=server.serve_forever, daemon=True)
        serving.start()
        try:
            for failure in (False, "503", "model"):
                entered.clear()
                release.clear()
                before = len(hits)
                primary = pool.submit(form, board, "/chat", text="先行")
                try:
                    assert entered.wait(10), "Provider did not receive first chat"
                    start = time.monotonic()
                    assert form(board, "/chat", text="重複") == (200, "お話中です")
                    elapsed = round((time.monotonic() - start) * 1000)
                    assert not primary.done() and hits[before:] == ["先行"]
                finally:
                    release.set()
                assert primary.result() == (200, "問題が発生しました" if failure else PHRASE)
                status, report = http(board, "GET", "/__fixture?audio=1", binary=True)
                assert status == 200
                submitted, output, rate, underruns, gap, level, peak = struct.unpack("<7I", report)
                print(
                    f"speaker: submitted={submitted}, output={output} at {rate}Hz, "
                    f"peak_q15={peak}, underruns={underruns}, longest_gap_us={gap}"
                )
                assert submitted and output and rate and peak
                print(f"provider={failure or 'completed'}; duplicate={elapsed}ms; provider_calls=1")
            failure = False
            assert form(board, "/chat", text="復帰") == (200, PHRASE)
            print("next chat passed")
        finally:
            release.set()
            server.shutdown()
            serving.join()


if __name__ == "__main__":
    if not __debug__:
        sys.exit("Run Python without -O to enable test assertions")
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    for name in ("mcp", "ai", "concurrent", "build-fixture"):
        mode = modes.add_parser(name)
        if name != "build-fixture":
            mode.add_argument("--board", type=lan, required=True)
        if name in ("build-fixture", "concurrent"):
            mode.add_argument("--bind", type=lan, required=True)
        if name == "build-fixture":
            mode.add_argument("-o", type=Path, required=True)
    args = parser.parse_args()
    if args.mode == "build-fixture":
        build(args.bind, args.o)
    elif args.mode == "mcp":
        mcp(args.board)
    elif args.mode == "ai":
        ai(args.board)
    else:
        concurrent(args.board, args.bind)
