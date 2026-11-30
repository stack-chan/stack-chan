"""Exercise XiaoZhi v1 with a local WebSocket peer and independent Opus codec."""

import argparse
import ipaddress
import json
import subprocess
import sys
import threading
from pathlib import Path

from websockets.sync.server import serve


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    ap.add_argument("--port", type=int, default=18560)
    ap.add_argument(
        "--wsl-oracle",
        help="Absolute Linux path to opus_oracle.py in the OpenClaw WSL distribution",
    )
    args = ap.parse_args()
    if not any(
        args.bind in ipaddress.ip_network(n)
        for n in ("10.0.0.0/8", "127.0.0.0/8", "192.168.0.0/16", "172.16.0.0/12")
    ):
        ap.error("Use a private or loopback IPv4 address")
    program = (
        ["wsl", "-d", "OpenClaw", "--", "python3", args.wsl_oracle]
        if args.wsl_oracle
        else [sys.executable, str(Path(__file__).with_name("opus_oracle.py"))]
    )

    def oracle(operation, data=None):
        return json.loads(
            subprocess.check_output(program + [operation], input=json.dumps(data), text=True)
        )

    packets = [bytes.fromhex(p) for p in oracle("generate")]
    complete = threading.Event()
    failures = []

    def use(sock):
        try:
            h = sock.request.headers
            assert (
                h["Protocol-Version"] == "1"
                and h["Client-Id"] == "test-client"
                and h["Device-Id"] == "test-device"
            )
            assert h["Authorization"] == "Bearer fixture"

            def recv_text():
                while True:
                    frame = sock.recv(10)
                    if isinstance(frame, str):
                        return json.loads(frame)

            def send(**message):
                sock.send(json.dumps(message))

            hello = recv_text()
            assert (
                hello["type"] == "hello"
                and hello["version"] == 1
                and hello["transport"] == "websocket"
            )
            assert hello["features"] == {"mcp": True} and hello["platform"] == "stack-chan"
            assert hello["audio_params"] == dict(
                format="opus", sample_rate=16000, channels=1, frame_duration=60
            )
            send(
                type="hello",
                version=1,
                transport="websocket",
                session_id="peer",
                audio_params=dict(format="opus", sample_rate=24000, channels=1, frame_duration=60),
            )
            start = dict(type="listen", state="start", mode="auto", session_id="peer")
            assert recv_text() == start
            send(
                type="mcp",
                session_id="peer",
                payload=dict(jsonrpc="2.0", id=2, method="tools/list"),
            )
            mcp = recv_text()
            assert mcp == dict(
                type="mcp",
                session_id="peer",
                payload=dict(jsonrpc="2.0", id=2, result={"tools": [], "nextCursor": ""}),
            )
            send(type="tts", state="start", session_id="unrelated-session")
            upload = []
            for _ in range(6):
                audio = sock.recv(10)
                assert isinstance(audio, bytes) and 0 < len(audio) <= 1275
                upload.append(audio.hex())
            stats = oracle("inspect", upload)
            assert stats["samples"] == 5760
            print("uplink", json.dumps(stats), flush=True)
            send(type="tts", state="start", session_id="peer")
            send(type="tts", state="sentence_start", session_id="peer", text="Hello")
            for i, packet in enumerate(packets):
                if i % 2:
                    sock.send([packet[:2], packet[2:]])
                else:
                    sock.send(packet)
            send(type="tts", state="stop", session_id="peer")
            assert recv_text() == start
            print("downlink packets=12 rate=24000 frame_ms=60; resumed listening", flush=True)
            while True:
                try:
                    sock.recv(15)
                except Exception as error:
                    from websockets.exceptions import ConnectionClosed

                    if isinstance(error, ConnectionClosed):
                        break
                    raise
        except Exception as error:
            failures.append(error)
        finally:
            complete.set()

    with serve(use, str(args.bind), args.port, compression=None, ping_interval=None) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        print("Listening", flush=True)
        if not complete.wait(160):
            failures.append(TimeoutError("No completed peer"))
        server.shutdown()
        thread.join()
    if failures:
        raise failures[0]
    print("Peer closed", flush=True)


if __name__ == "__main__":
    main()
