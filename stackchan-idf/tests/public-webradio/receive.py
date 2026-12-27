"""Receive the production Radio Paradise stream twice, closing only our own socket."""

import http.client
import time
from contextlib import closing


def receive(attempt):
    with closing(
        http.client.HTTPConnection("stream-tx1.radioparadise.com", timeout=10)
    ) as connection:
        connection.request("GET", "/mp3-128")
        with connection.getresponse() as response:
            print(attempt, response.status, response.getheader("Content-Type"), flush=True)
            if response.status != 200 or response.getheader("Content-Type") != "audio/mpeg":
                raise RuntimeError("Expected direct MP3 stream")
            total = 0
            start = None
            checkpoint = 5
            while True:
                block = response.read1(4096)
                if not block:
                    raise EOFError("Station closed early")
                now = time.monotonic()
                if start is None:
                    start = now
                total += len(block)
                elapsed = now - start
                if elapsed >= checkpoint:
                    print(f"{attempt=} {elapsed=:.3f} {total=}", flush=True)
                    checkpoint = (int(elapsed) // 5 + 1) * 5
                if elapsed >= 30:
                    return


def main():
    receive(1)
    time.sleep(3)
    receive(2)


if __name__ == "__main__":
    main()
