"""A credential-free WebSocket transcription peer and a local streaming Responses fixture."""

import json
import queue
import threading
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from websockets.sync.server import serve

users = ("はじめの質問", "失敗する質問", "続きの質問")
answers = ("こんにちは。元気！", "", "はい。どうぞ！")


def sentence_list(answer):
    return answer.replace("！", "。").strip("。").split("。")


class Peer:
    def __init__(self, address, allowed):
        self.address = address
        self.allowed = allowed
        self.connections = queue.Queue()
        self.requests = queue.Queue()
        self.errors = queue.Queue()
        self.closed = threading.Event()
        self.count = 0
        self.lock = threading.Lock()

    def check_body(self, data, index):
        if index >= len(users) or data.get("stream") is not True or data.get("store") is not False:
            raise ValueError("Unexpected request flags or extra turn")
        if not data.get("model") or "スタックちゃん" not in data.get("instructions", ""):
            raise ValueError("The guest lost its model or instructions")
        history = []
        for message in data["input"]:
            history.append((message["role"], "".join(v["text"] for v in message["content"])))
        expected = []
        for i in range(index + 1):
            expected.append(("user", users[i]))
            if i < index and answers[i]:
                expected.append(("assistant", answers[i]))
        if history != expected:
            raise ValueError("Original request history or failed-turn ordering changed")

    def __enter__(self):
        parent = self

        class Replies(BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def do_POST(self):
                if self.client_address[0] != parent.allowed or self.path != "/v1/responses":
                    self.send_error(403)
                    return
                try:
                    if self.headers.get("Authorization") is not None:
                        raise ValueError("Credentials were attached to the local fixture")
                    n = int(self.headers.get("Content-Length", 0))
                    if not 0 < n <= 65536:
                        raise ValueError("Expected bounded POST body")
                    data = json.loads(self.rfile.read(n))
                    with parent.lock:
                        index = parent.count
                        parent.check_body(data, index)
                        parent.count += 1
                    if index == 1:
                        self.send_error(503)
                        parent.requests.put(index)
                        return
                    item = {
                        "id": f"m{index}",
                        "type": "message",
                        "role": "assistant",
                        "content": [{"type": "output_text", "text": answers[index]}],
                    }
                    terminal = {
                        "type": "response.completed",
                        "response": {"id": f"r{index}", "status": "completed", "output": [item]},
                    }
                    event = b"data: " + json.dumps(terminal, ensure_ascii=False).encode() + b"\n\n"
                    self.send_response(200)
                    self.send_header("Content-Type", "text/event-stream")
                    self.send_header("Transfer-Encoding", "chunked")
                    self.end_headers()
                    for i in range(0, len(event), 13):
                        chunk = event[i : i + 13]
                        self.wfile.write(f"{len(chunk):x}\r\n".encode() + chunk + b"\r\n")
                    self.wfile.write(b"0\r\n\r\n")
                    self.wfile.flush()
                    parent.requests.put(index)
                except Exception as error:
                    parent.errors.put(error)
                    self.send_error(400)

        def connected(ws):
            if ws.remote_address[0] != self.allowed:
                ws.close(1008)
                return
            self.connections.put(ws)
            self.closed.wait(120)

        self.stack = ExitStack()
        try:
            http = self.stack.enter_context(ThreadingHTTPServer((self.address, 8518), Replies))
            ws = self.stack.enter_context(serve(connected, self.address, 8080, compression=None))
            for server in [http, ws]:
                thread = threading.Thread(target=server.serve_forever, daemon=True)
                thread.start()
                self.stack.callback(server.shutdown)
            return self
        except BaseException:
            self.stack.close()
            raise

    def __exit__(self, *_):
        self.closed.set()
        self.stack.close()

    def exercise(self, wait_audio):
        ws = self.connections.get(timeout=40)
        for i, message in enumerate(users):
            request = json.dumps({"role": "user", "message": message}, ensure_ascii=False)
            ws.send(request.encode() if i == 1 else request)
            try:
                consumed = self.requests.get(timeout=12)
            except queue.Empty:
                if not self.errors.empty():
                    raise self.errors.get() from None
                raise
            if consumed != i:
                raise RuntimeError("Wrong HTTP request order")
            if i == 1:
                try:
                    ws.recv(timeout=1)
                except TimeoutError:
                    pass
                else:
                    raise RuntimeError("503 produced an assistant response")
                continue
            for sentence in sentence_list(answers[i]):
                item = ws.recv(timeout=15)
                if not isinstance(item, str) or json.loads(item) != {
                    "role": "assistant",
                    "message": sentence,
                }:
                    raise RuntimeError("Unexpected assistant WebSocket frame")
                wait_audio(sentence)
