"""Measure a caller-supplied HTTP audio fixture twice without retaining the body."""

import argparse
import http.client
import time
from contextlib import closing


def receive(attempt, host, path):
    with closing(http.client.HTTPConnection(host, timeout=10)) as connection:
        connection.request("GET", path)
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


def main(host, path):
    receive(1, host, path)
    time.sleep(3)
    receive(2, host, path)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="Local or authorized fixture HTTP host")
    parser.add_argument("path", help="Fixture path")
    args = parser.parse_args()
    main(args.host, args.path)
