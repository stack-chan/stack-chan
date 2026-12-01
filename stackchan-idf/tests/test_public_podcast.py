"""HTTP contract checks for the public Podcast PC probe."""

import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread

from public_podcast import fetch


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/hop/"):
            self.send_response(302)
            self.send_header("Location", self.path[4:])
            self.end_headers()
            return
        responses = {
            "/full": (200, "", b"abcde"),
            "/valid": (206, "bytes 0-3/10", b"abcd"),
            "/offset": (206, "bytes 1-4/10", b"abcd"),
            "/end": (206, "bytes 0-2/10", b"abcd"),
            "/short": (206, "bytes 0-3/10", b"abc"),
            "/long": (206, "bytes 0-3/10", b"abcde"),
        }
        status, span, body = responses[self.path]
        self.send_response(status)
        if span:
            self.send_header("Content-Range", span)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class AudioRangeTest(unittest.TestCase):
    def test_audio_requires_its_own_redirect_and_exact_partial_response(self):
        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
            thread = Thread(target=server.serve_forever)
            thread.start()
            try:
                base = f"http://127.0.0.1:{server.server_port}"
                _, _, artwork = fetch(base + "/hop/full", 8)
                self.assertTrue(artwork["hops"])
                for path in (
                    "/full",
                    "/valid",
                    "/hop/full",
                    "/hop/offset",
                    "/hop/end",
                    "/hop/short",
                    "/hop/long",
                ):
                    with self.subTest(path=path), self.assertRaises(ValueError):
                        fetch(base + path, 4, sample=True)
                data, _, metadata = fetch(base + "/hop/valid", 4, sample=True)
                self.assertEqual(data, b"abcd")
                self.assertEqual(metadata["content_range"], "bytes 0-3/10")
            finally:
                server.shutdown()
                thread.join()


if __name__ == "__main__":
    unittest.main()
