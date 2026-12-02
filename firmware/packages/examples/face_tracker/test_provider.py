"""Serve synthetic UnitV2 detection records for a CoreS3 test on the local network."""
import argparse
import json
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        if self.path != "/func/result":
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", "multipart/x-mixed-replace")
        self.end_headers()
        boxes = [{"x": 300, "y": 0, "w": 40, "h": 20}, {"x": 390, "y": 100, "w": 40, "h": 20}]
        try:
            tick = 0
            while True:
                payload = json.dumps({"face": [boxes[(tick // 30) % 2]]}).encode() + b"|"
                for part in (payload[:12], payload[12:]):
                    self.wfile.write(part)
                    self.wfile.flush()
                tick += 1
                time.sleep(.1)
        except (BrokenPipeError, ConnectionResetError):
            return

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", required=True)
    parser.add_argument("--port", type=int, default=8081)
    args = parser.parse_args()
    ThreadingHTTPServer((args.bind, args.port), Handler).serve_forever()
