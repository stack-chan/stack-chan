"""Build and exercise a WebSocket voice-path MOD with a private LAN peer on port 8517."""

import argparse
import base64
import importlib
import io
import json
import math
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[3]
ROOT = FIRMWARE / "ports/esp_idf"
sys.path.insert(0, str(FIRMWARE / "packages/examples/chat_audioio/tests"))
sys.path.insert(0, str(HERE.parent))
serial_fixture = importlib.import_module("cores3")
websocket_settings = importlib.import_module("websocket_settings").websocket_settings

SERVICES = {
    "openai": ("openAIRealtime", 24000),
    "gemini": ("googleGeminiLive", 24000),
    "deepgram": ("deepgramAgent", 16000),
    "hume": ("humeAIEVI", 48000),
    "eleven": ("elevenLabsAgent", 16000),
}


def build(args):
    chat = {"type": SERVICES[args.service][0], "apiKey": "test-local-only"}
    if args.service in ("hume", "eleven"):
        chat["configID" if args.service == "hume" else "agentID"] = "local-id"
    with tempfile.TemporaryDirectory() as temporary:
        unit = Path(temporary) / "local.cpp"
        unit.write_text(
            websocket_settings(chat)
            + f'#define STACKCHAN_CHAT_AUDIOIO_FIXTURE "ws://{args.bind}:8517/realtime-fixture"\n'
            + f'#include "{(HERE / "mod.cpp").as_posix()}"\n',
            encoding="utf8",
        )
        subprocess.run(
            [sys.executable, ROOT / "tools/mod.py", "build", unit, "-o", args.output], check=True
        )


def configure(peer, service):
    send = serial_fixture.send
    if service == "eleven":
        send(peer, "conversation_initiation_metadata")
        return
    if service != "gemini":
        send(
            peer,
            {"hume": "chat_metadata", "openai": "session.created", "deepgram": "Welcome"}[service],
        )
    first = json.loads(peer.recv(timeout=12))
    if service == "gemini":
        assert not first["setup"]["tools"]["functionDeclarations"]
        peer.send('{"setupComplete":{}}')
    elif service == "hume":
        assert first["type"] == "session_settings" and not first["tools"]
    elif service == "openai":
        assert not first["session"]["tools"]
        send(peer, "session.updated")
    else:
        assert not first["agent"]["think"]["functions"]
        send(peer, "SettingsApplied")


def microphone(service, frame):
    if isinstance(frame, bytes):
        return frame if service == "deepgram" else b""
    value = json.loads(frame)
    if service == "gemini":
        chunks = value.get("realtimeInput", {}).get("mediaChunks", [])
        field = chunks[0]["data"] if chunks else ""
    elif service == "hume":
        field = value.get("data", "") if value.get("type") == "audio_input" else ""
    else:
        field = value.get("audio" if service == "openai" else "user_audio_chunk", "")
    return base64.b64decode(field, validate=True)


def reply(peer, service, samples):
    send = serial_fixture.send
    if service == "deepgram":
        send(peer, "AgentStartedSpeaking")
        peer.send(samples)
        send(peer, "AgentAudioDone")
        return
    if service == "hume":
        with io.BytesIO() as container:
            with wave.open(container, "wb") as wav:
                wav.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
                wav.writeframes(samples)
            samples = container.getvalue()
    encoded = base64.b64encode(samples).decode()
    if service == "openai":
        send(peer, "response.created")
        message = {"type": "response.output_audio.delta", "delta": encoded}
        end = {"type": "response.done"}
    elif service == "gemini":
        part = {"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": encoded}}
        message = {"serverContent": {"modelTurn": {"parts": [part]}}}
        end = {"serverContent": {"turnComplete": True}}
    elif service == "hume":
        message = {"type": "audio_output", "data": encoded}
        end = {"type": "assistant_end"}
    else:
        message = {"type": "audio", "audio_event": {"audio_base_64": encoded}}
        end = {"type": "ping", "ping_event": {"event_id": 37}}
    wire = json.dumps(message)
    middle = wire.index(encoded) + len(encoded) // 2
    peer.send([wire[:middle], wire[middle:]])
    peer.send(json.dumps(end))


def run(args):
    import serial
    from esptool.reset import HardReset
    from websockets.sync.server import serve

    fixture = serial_fixture
    with serial.Serial(port=None, baudrate=115200, timeout=0.1) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        listener = threading.Thread(target=fixture.listen, args=(port,), daemon=True)
        listener.start()
        try:
            HardReset(port, uses_usb=True)()
            fixture.wait("mod-boot: ready", timeout=40)
            fixture.board_ip = fixture.wait(r"Wi-Fi address (\d+\.\d+\.\d+\.\d+)", timeout=40)[1]
            with serve(fixture.handler, args.bind, 8517, compression=None) as server:
                thread = threading.Thread(target=server.serve_forever)
                thread.start()
                try:
                    face = fixture.wait(r"ui-lcd: presented screen=0 bar=(\d+)", timeout=10)
                    if face[1] == "0":
                        start = len(fixture.lines)
                        port.write(b"tap 120 150\n")
                        port.flush()
                        fixture.wait("ui-lcd: presented screen=0 bar=1", start)
                    for x, y, expected in (
                        (300, 18, "ui-lcd: presented screen=0 bar=1 drawer=1"),
                        (225, 22, "ui-touch: release x=225 y=22 event=65537"),
                    ):
                        start = len(fixture.lines)
                        port.write(f"tap {x} {y}\n".encode())
                        port.flush()
                        fixture.wait(expected, start)
                        time.sleep(0.3)
                    peer = fixture.peer_queue.get(timeout=15)
                    configure(peer, args.service)
                    rate = SERVICES[args.service][1]
                    frames = rate // 2
                    for turn in range(2):
                        signal = struct.pack(
                            f"<{frames}h",
                            *(
                                int(3500 * math.sin(i * 2 * math.pi * (300 + 100 * turn) / rate))
                                for i in range(frames)
                            ),
                        )
                        required = 320 if args.service in ("openai", "deepgram") else 640
                        levels = set()
                        received = 0
                        deadline = time.monotonic() + 7
                        while received < 5:
                            frame = peer.recv(timeout=max(0, deadline - time.monotonic()))
                            raw = microphone(args.service, frame)
                            if not raw and isinstance(frame, str):
                                assert json.loads(frame).get("type") in ("pong", "KeepAlive")
                                continue
                            assert len(raw) == required
                            received += 1
                            levels.update(raw if required == 320 else struct.unpack("<320h", raw))
                        print(
                            f"turn={turn + 1} microphone_samples=1600 distinct_levels={len(levels)}",
                            flush=True,
                        )
                        before_reply = len(fixture.lines)
                        reply(peer, args.service, signal)
                        until = time.monotonic() + 7
                        quiet = False
                        while time.monotonic() < until:
                            try:
                                data = peer.recv(timeout=0.15)
                            except TimeoutError:
                                quiet = True
                                continue
                            if quiet and len(microphone(args.service, data)) == required:
                                break
                        else:
                            raise TimeoutError("microphone did not resume after the reply")
                        if args.require_render_trace:
                            fixture.wait("voice-render: overlap", before_reply, timeout=4)
                    start = len(fixture.lines)
                    peer.close()
                    summary = fixture.wait(
                        r"voice-render: lease_us=.*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
                        start,
                        20,
                    )
                    submitted, output, peak, gaps = map(int, summary.groups())
                    assert submitted == frames * 3 and abs(output - 72000) <= 2 and peak > 0
                    overlap = re.compile(r"overlap frames=(\d+) span_us=(\d+) max_gap_us=(\d+)")
                    spans = [
                        tuple(map(int, m.groups()))
                        for line in fixture.lines
                        if (m := overlap.search(line))
                    ]
                    samples = sum(count - 1 for count, _, _ in spans)
                    elapsed = sum(duration for _, duration, _ in spans)
                    timing = ""
                    if spans or args.require_render_trace:
                        assert len(spans) >= 2 and samples and elapsed
                        fps = samples * 1_000_000 / elapsed
                        longest = max(gap for _, _, gap in spans) / 1000
                        timing = f" fps={fps:.2f} max_frame_ms={longest:.3f}"
                    print(
                        f"PASS {args.service}: 2 turns, submitted={submitted} mixer={output} "
                        f"peak={peak} underruns={gaps}{timing}"
                    )
                finally:
                    server.shutdown()
                    thread.join()
        finally:
            fixture.stopped.set()
            listener.join(2)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    for command in ("build", "run"):
        mode = modes.add_parser(command)
        mode.add_argument("--bind", type=serial_fixture.private_ip, required=True)
        mode.add_argument("--service", choices=SERVICES, required=True)
        if command == "run":
            mode.add_argument("--port", required=True)
            mode.add_argument("--require-render-trace", action="store_true")
        else:
            mode.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    (build if args.mode == "build" else run)(args)
