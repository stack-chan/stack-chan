"""Check a routed Live session using a LAN-only TLS/Opus peer and a CoreS3."""

import argparse
import io
import ipaddress
import json
import math
import subprocess
import sys
import tempfile
import time
import wave
from array import array
from pathlib import Path

from controls import choose

PACKAGE = Path(__file__).resolve().parents[1]
ROOT = PACKAGE.parents[2] / "ports/esp_idf"


def build(a):
    settings = {
        "route": "webrtc",
        "delegation": a.delegation,
        "live": {"apiKey": "fixture-live-key", "model": "fixture-live"},
    }
    if a.delegation == "hosted":
        settings["llm"] = {"model": "fixture-hosted"}
    elif a.delegation == "client":
        settings["llm"] = {
            "apiKey": "fixture-model",
            "model": "fixture-model",
            "endpoint": f"https://{a.bind}:8521/v1/responses",
        }
    with tempfile.TemporaryDirectory() as folder:
        config = Path(folder) / "config.json"
        config.write_text(json.dumps(settings), encoding="utf8")
        subprocess.run([sys.executable, PACKAGE / "build.py", config, "-o", a.build], check=True)


def drive(a):
    import winsound

    import serial

    sys.path.insert(0, str(ROOT / "tests/hil"))
    from drawer_screen_cores3 import Console

    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = a.port
        uart.rts = uart.dtr = False
        uart.open()
        c = Console(uart)

        choose(c, 1)
        c.wait(r"live-session: connected", 95)
        stream = io.BytesIO()
        with wave.open(stream, "wb") as wav:
            wav.setparams((1, 2, 16000, 0, "NONE", "not compressed"))
            wav.writeframes(
                array(
                    "h", (int(4600 * math.sin(2 * math.pi * 421 * i / 16000)) for i in range(64000))
                ).tobytes()
            )
        winsound.PlaySound(stream.getvalue(), winsound.SND_MEMORY)
        time.sleep(2)
        choose(c, 2)
        m = c.wait(
            r"live-session: capture=(\d+) output=(\d+) peak=(\d+) code=(-?\d+) http=(\d+)", 25
        )
        assert (
            int(m[1]) > 50
            and int(m[2]) > 48000
            and int(m[3]) > 0
            and int(m[4]) == 0
            and int(m[5]) == 201
        )
        print(m[0], flush=True)
        c.wait(r"live-session: ended state=0\b", 10)


def exercise(a):
    with tempfile.TemporaryFile(mode="w+", encoding="utf8") as out:
        peer = subprocess.Popen(
            [
                sys.executable,
                "-u",
                ROOT / "components/live_peer/tests/peer_fixture.py",
                "--bind",
                str(a.bind),
                "--device",
                str(a.device),
                "--tls",
                a.certificates,
                "--delegation",
                a.delegation,
            ],
            stdout=out,
            stderr=subprocess.DEVNULL,
        )
        try:
            time.sleep(2)
            if peer.poll() is not None:
                raise RuntimeError("Private peer did not start")
            drive(a)
        finally:
            peer.terminate()
            peer.wait(10)
        out.seek(0)
        (result,) = [json.loads(line) for line in out if line.startswith("{")]
        assert (
            result["delegation"] == a.delegation and result["channel"] and result["closed_by_event"]
        )
        assert result["input_marker_packets"] >= 5
        expected = int(a.delegation == "client")
        assert result.get("commentary", 0) == result["model_calls"] == expected
        print(json.dumps(result), flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    p.add_argument("--device", type=ipaddress.IPv4Address)
    p.add_argument("--delegation", choices=("none", "hosted", "client"), required=True)
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument("--build", type=Path)
    group.add_argument("--port")
    p.add_argument("--certificates", type=Path)
    a = p.parse_args()
    if not any(
        a.bind in ipaddress.ip_network(net)
        for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "127.0.0.0/8")
    ):
        p.error("the fixture requires a private IPv4 address")
    if a.port and not (a.device and a.certificates):
        p.error("--device and --certificates are required for a device trial")
    build(a) if a.build else exercise(a)
