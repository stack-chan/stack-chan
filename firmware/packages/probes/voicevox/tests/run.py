"""Run a real guest against a loopback VOICEVOX wire fixture. Requires Node and curl."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import json
import struct
import subprocess
import sys
import tempfile
import threading
from urllib.parse import parse_qs, urlsplit

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parents[3] / "ports/esp_idf/tools"))
from mod import unpack

COUNT = 48013
QUERY = json.dumps({"accent_phrases": [], "outputSamplingRate": 24000, "outputStereo": False}).encode()
def chunk(tag, data):
    return tag + struct.pack("<I", len(data)) + data + bytes(len(data) % 2)

def wave(case):
    fmt = struct.pack("<HHIIHH", 1, 2 if case == "stereo" else 1, 24000, 48000, 2, 16)
    pcm = b"".join(struct.pack("<h", (i % 30000) - 15000) for i in range(COUNT))
    body = b"WAVE" + chunk(b"JUNK", b"odd") + chunk(b"fmt ", fmt) + chunk(b"data", pcm) + chunk(b"LIST", b"end")
    result = b"RIFF" + struct.pack("<I", len(body)) + body
    return result[:-19] if case == "truncated" else result

with tempfile.TemporaryDirectory() as tmp:
    mod, _ = unpack(Path(sys.argv[1]).read_bytes())
    wasm = Path(tmp) / "voicevox.wasm"
    wasm.write_bytes(mod)
    if len(sys.argv) > 2:
        subprocess.run([sys.argv[2], wasm], check=True, timeout=30)
    for case in ["ok", "stereo", "truncated", "provider-error"]:
        requests = []
        class Endpoint(BaseHTTPRequestHandler):
            def log_message(self, *args): pass
            def do_POST(self):
                path = urlsplit(self.path)
                args = parse_qs(path.query)
                assert args["speaker"] == ["1"]
                body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
                if path.path == "/audio_query":
                    assert args["text"] == ["こんにちは、スタックチャンです。"] and not body
                    assert self.headers["Content-Type"] == "application/x-www-form-urlencoded"
                    payload = QUERY
                else:
                    assert path.path == "/synthesis" and body == QUERY
                    assert self.headers["Content-Type"] == "application/json"
                    payload = wave(case)
                requests.append(path.path)
                self.send_response(503 if case == "provider-error" and path.path == "/synthesis" else 200)
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload)
        with ThreadingHTTPServer(("127.0.0.1", 0), Endpoint) as server:
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                subprocess.run(["node", HERE/"guest.mjs", wasm, str(server.server_port), case, str(COUNT)],
                               check=True, timeout=30)
            finally:
                server.shutdown()
                thread.join()
        assert requests == ["/audio_query", "/synthesis"]
