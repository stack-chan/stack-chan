"""Receive the production Radio Paradise stream twice, closing only our own socket."""
import http.client
import time

for attempt in range(1, 3):
    start = time.monotonic()
    connection = http.client.HTTPConnection("stream-tx1.radioparadise.com", timeout=10)
    try:
        connection.request("GET", "/mp3-128")
        response = connection.getresponse()
        print(attempt, response.status, response.getheader("Content-Type"), flush=True)
        if response.status != 200 or response.getheader("Content-Type") != "audio/mpeg":
            raise RuntimeError("Expected direct MP3 stream")
        total = 0
        checkpoint = 5
        while time.monotonic() - start < 30:
            block = response.read(4096)
            if not block:
                raise EOFError("Station closed early")
            total += len(block)
            elapsed = time.monotonic() - start
            if elapsed >= checkpoint:
                print(f"{attempt=} {elapsed=:.3f} {total=}", flush=True)
                checkpoint += 5
    finally:
        connection.close()
    if attempt == 1:
        time.sleep(3)
