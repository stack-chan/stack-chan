import argparse
import base64
import ipaddress
import json
import math
import queue
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from agent_fixtures import measure_agent

peer_queue = queue.Queue()
lines = []
errors = []
stopped = threading.Event()
board_ip = None


def listen(ser):
    import serial

    batch = b""
    while not stopped.is_set():
        try:
            buf = ser.read(ser.in_waiting or 1)
        except (OSError, serial.SerialException):
            ser.close()
            time.sleep(0.2)
            ser.open()
            continue
        entries = (batch + buf).split(b"\n")
        batch = entries.pop()[-4096:]
        for entry in entries:
            line = entry.decode(errors="replace")
            if any(
                v in line
                for v in ("[trap]", "MOD event", "Guru Meditation", "mod-boot: reject", "abort()")
            ):
                errors.append(line)
            if any(
                v in line
                for v in (
                    "ui-touch: release",
                    "ui-lcd: presented",
                    "Wi-Fi address",
                    "mod-boot: ready",
                    "voice-render:",
                    "mod-boot: reject",
                    "[trap]",
                    "mod-calls: media op",
                )
            ):
                lines.append(line)
                if "ui-lcd: presented" not in line:
                    print(line, flush=True)


def wait(pattern, start=0, timeout=15):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if errors:
            raise RuntimeError(errors[-1])
        for line in lines[start:]:
            m = re.search(pattern, line)
            if m:
                return m
        time.sleep(0.025)
    raise RuntimeError("board did not report " + pattern)


def handler(conn):
    from websockets.exceptions import ConnectionClosed

    if (
        conn.remote_address[0] != board_ip
        or conn.request.path != "/realtime-fixture"
        or any(
            key in conn.request.headers for key in ("Authorization", "X-Hume-Api-Key", "xi-api-key")
        )
    ):
        conn.close(1008)
        return
    peer_queue.put(conn)
    try:
        while not stopped.wait(0.1) and conn.state.name == "OPEN":
            pass
    except ConnectionClosed:
        pass


def send(peer, kind, **fields):
    peer.send(json.dumps({"type": kind, **fields}, ensure_ascii=False))


def measure_threshold(peer, trial, args):
    deepgram = args.threshold == "deepgram"
    send(peer, "Welcome" if deepgram else "session.created")
    config = json.loads(peer.recv(timeout=10))
    assert config["type"] == ("Settings" if deepgram else "session.update")
    send(peer, "SettingsApplied" if deepgram else "session.updated")
    count = 0
    codes = set()
    for _ in range(5):
        frame = peer.recv(timeout=7)
        chunk = frame if deepgram else base64.b64decode(json.loads(frame)["audio"], validate=True)
        assert len(chunk) == 320
        codes.update(chunk)
        count += len(chunk)
    print(
        f"trial={trial + 1} mic_8000_samples={count} distinct_alaw_codes={len(codes)}", flush=True
    )
    assert count == 1600
    if trial:
        k = len(lines)
        peer.close(1000)
        wait("voice-render: lease_us=", k)
        return
    rate = 16000 if deepgram else 24000

    def samples(frames):
        return struct.pack(
            f"<{frames}h",
            *[int(3600 * math.sin(2 * math.pi * 440 * j / rate)) for j in range(frames)],
        )

    def ack(timeout):
        until = time.monotonic() + timeout
        while (left := until - time.monotonic()) > 0:
            try:
                data = peer.recv(timeout=left)
            except TimeoutError:
                return False
            if isinstance(data, str) and json.loads(data).get("fixture") == "submitted":
                return True
        return False

    send(peer, "AgentStartedSpeaking" if deepgram else "response.created")
    if deepgram:
        pcm = samples(4960)
        peer.send(pcm[:7998])
        assert not ack(0.22), "released binary before 250ms"
        peer.send(pcm[7998:8000])
        assert ack(4), "held binary after threshold"
        peer.send(pcm[8000:])
        send(peer, "ConversationText", role="assistant", content="こんにちは")
        send(peer, "AgentAudioDone")
        expected = 4960 + 4000
    else:
        encoded = base64.b64encode(samples(7200)).decode()

        def parts():
            yield '{"type":"response.output_audio.delta","delta":"' + encoded[:15996]
            assert not ack(0.22), "released incomplete scalar before 250ms"
            yield encoded[15996:16000]
            assert ack(4), "held partial scalar past 250ms"
            yield encoded[16000:] + '"}'

        peer.send(parts())
        send(peer, "response.output_audio_transcript.delta", delta="こんにちは")
        send(peer, "response.output_audio_transcript.done")
        send(peer, "response.done")
        expected = 7200 + 6000
    until = time.monotonic() + 10
    while time.monotonic() < until:
        data = peer.recv(timeout=10)
        if (deepgram and isinstance(data, bytes)) or (
            not deepgram
            and isinstance(data, str)
            and json.loads(data).get("type") == "input_audio_buffer.append"
        ):
            break
    else:
        raise RuntimeError("microphone did not resume after playback")
    send(
        peer,
        "Error" if deepgram else "error",
        description="local fixture",
        error={"message": "local fixture"},
    )
    k = wait(
        r"voice-render: lease_us=.*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
        timeout=20,
    )
    submitted, output, peak, gaps = map(int, k.groups())
    print(
        f"{args.threshold} cutoff=250ms submitted={submitted} expected={expected} output={output} peak={peak} underruns={gaps}",
        flush=True,
    )
    assert submitted == expected and abs(output - expected * 48000 / rate) <= 2 and peak > 0


def run(args):
    import serial
    from esptool.reset import HardReset
    from websockets.sync.server import serve

    global board_ip
    bind = args.bind
    with serial.Serial(port=None, baudrate=115200, timeout=0.1) as ser:
        ser.port = args.port
        ser.dtr = ser.rts = False
        ser.open()
        ser.reset_input_buffer()
        th = threading.Thread(target=listen, args=(ser,), daemon=True)
        th.start()
        try:
            HardReset(ser, uses_usb=True)()
            wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", timeout=40)
            board_ip = wait(r"Wi-Fi address (\d+\.\d+\.\d+\.\d+)", timeout=40).group(1)

            def tap(x, y):
                k = len(lines)
                ser.write(f"tap {x} {y}\n".encode())
                ser.flush()
                wait(f"ui-touch: release x={x} y={y}", k)
                time.sleep(0.28)

            with serve(handler, bind, 8517, compression=None) as server:
                worker = threading.Thread(target=server.serve_forever)
                worker.start()
                try:
                    tap(120, 150)
                    tap(300, 22)
                    wait("drawer=1", timeout=5)
                    tap(280, 22)
                    for trial in range(2):
                        peer = peer_queue.get(timeout=15)
                        if args.threshold in ("gemini", "hume", "eleven"):
                            measure_agent(peer, args.threshold, args.signal_ms, send, wait)
                            print(
                                "PASS speaker boundary, returned microphone and tool result",
                                flush=True,
                            )
                            break
                        if args.threshold:
                            measure_threshold(peer, trial, args)
                            if not trial:
                                peer.close()
                                try:
                                    unexpected = peer_queue.get(timeout=1)
                                except queue.Empty:
                                    pass
                                else:
                                    unexpected.close()
                                    raise AssertionError("unsolicited reconnect")
                                tap(280, 22)
                            continue
                        send(peer, "session.created")
                        config = json.loads(peer.recv(timeout=10))
                        assert (
                            config["type"] == "session.update"
                            and config["session"]["audio"]["input"]["format"]["type"]
                            == "audio/pcma"
                        )
                        assert config["session"]["audio"]["output"]["voice"] == "marin"
                        send(peer, "session.updated")
                        count = 0
                        codes = set()
                        for _ in range(5):
                            m = json.loads(peer.recv(timeout=7))
                            assert m["type"] == "input_audio_buffer.append"
                            chunk = base64.b64decode(m["audio"], validate=True)
                            assert len(chunk) == 320
                            codes.update(chunk)
                            count += len(chunk)
                        print(
                            f"trial={trial + 1} mic_8000_samples={count} distinct_alaw_codes={len(codes)}",
                            flush=True,
                        )
                        assert count == 1600
                        if trial:
                            k = len(lines)
                            peer.close(1000)
                            wait("voice-render: lease_us=", k)
                            break
                        send(peer, "response.created")
                        send(peer, "response.output_audio_transcript.delta", delta="こんにちは")
                        send(peer, "response.output_audio_transcript.done")
                        for i in range(12):
                            pcm = struct.pack(
                                "<960h",
                                *[
                                    int(4400 * math.sin(2 * math.pi * 420 * (j + 960 * i) / 24000))
                                    for j in range(960)
                                ],
                            )
                            payload = json.dumps(
                                {
                                    "type": "response.output_audio.delta",
                                    "delta": base64.b64encode(pcm).decode(),
                                }
                            )
                            peer.send([payload[:27], payload[27:]])
                            time.sleep(0.038)
                        send(
                            peer,
                            "response.output_item.done",
                            item={
                                "type": "function_call",
                                "call_id": "mood",
                                "name": "set_emotion",
                                "arguments": '{"emotion":"happy"}',
                            },
                        )
                        until = time.monotonic() + 8
                        while time.monotonic() < until:
                            reply = json.loads(peer.recv(timeout=8))
                            if reply.get("item", {}).get("call_id") == "mood":
                                break
                        assert json.loads(reply["item"]["output"]) == "Emotion set to HAPPY"
                        send(peer, "response.done")
                        send(peer, "error", error={"message": "fixture error"})
                        k = wait(
                            r"voice-render: lease_us=.*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
                            timeout=20,
                        )
                        submitted, output, peak, gaps = map(int, k.groups())
                        assert submitted >= 11520 and output and peak
                        print(
                            f"trial=1 playback_24k_frames={submitted} mixer_48k_frames={output} peak={peak} underruns={gaps}",
                            flush=True,
                        )
                        peer.close()
                        try:
                            unexpected = peer_queue.get(timeout=1)
                        except queue.Empty:
                            pass
                        else:
                            unexpected.close()
                            raise AssertionError("unsolicited reconnect")
                        tap(280, 22)
                    if args.threshold in ("gemini", "hume", "eleven"):
                        return
                    print(
                        "PASS CoreS3 drawer, microphone capture, playback, manual restart and peer close",
                        flush=True,
                    )
                finally:
                    server.shutdown()
                    worker.join()
        finally:
            stopped.set()
            th.join(2)


def private_ip(value):
    ip = ipaddress.IPv4Address(value)
    if not any(
        ip in ipaddress.ip_network(net) for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    ):
        raise argparse.ArgumentTypeError("Supply the fixture server's private LAN IPv4 address")
    return str(ip)


def build(args):
    provider = {
        None: "openAIRealtime",
        "openai": "openAIRealtime",
        "deepgram": "deepgramAgent",
        "gemini": "googleGeminiLive",
        "hume": "humeAIEVI",
        "eleven": "elevenLabsAgent",
    }[args.threshold]
    id_key = {"hume": "configID", "eleven": "agentID"}.get(args.threshold)
    explicit_id = (
        f'Preference::setText("chat","{id_key}","local-id",v).isErr() || ' if id_key else ""
    )
    ack = (
        "auto rc=stackchan::dispatch(def,e);static bool notified{};if(!socketOwned||phase!=Phase::speaker)notified=false;"
        "if(e==SC_TIMER&&rc==SC_OK&&!notified&&phase==Phase::speaker){auto stats=stackchan::voice::AudioRuntime{}.playbackStats();"
        'if(stats.isOk()&&stats.value().submitted_frames){notified=true;stackchan::websocket::send(R"({"fixture":"submitted"})");}}return rc;'
        if args.threshold
        else "return stackchan::dispatch(def,e);"
    )
    if args.threshold in ("gemini", "hume", "eleven"):
        ack = (
            "const bool wasPlaying=phase==Phase::speaker;"
            + ack.removesuffix("return rc;")
            + (
                "if(wasPlaying&&phase==Phase::microphone&&rc==SC_OK){auto s=stackchan::voice::AudioRuntime{}.playbackStats();"
                "if(s.isOk()){const uint32_t m[]={s.value().underruns,s.value().longest_gap_us};"
                "stackchan::websocket::sendBinary({reinterpret_cast<const uint8_t*>(m),sizeof(m)});}}return rc;"
            )
        )
    firmware = Path(__file__).resolve().parents[4]
    root = firmware / "ports/esp_idf"
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "fixture.cpp"
        source.write_text(
            '#include "stackchan/preferences.hpp"\n'
            f'#include "{(firmware / "packages/examples/chat_audioio/defaults.hpp").as_posix()}"\n'
            "#undef STACKCHAN_MOD\n"
            '#define STACKCHAN_MOD(def) extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version(){return 1;} '
            'extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t e){if(e==SC_CONTEXT_CREATED){using namespace stackchan;static PreferenceBuffer<2048> v;'
            "if("
            + explicit_id
            + 'Preference::setText("chat","type","'
            + provider
            + '",v).isErr() || Preference::setText("chat","specifier","'
            + provider
            + '",v).isErr() || Preference::setText("chat","instructions",chat_audioio::defaultInstructions,v).isErr() || Preference::setText("chat","voiceID","marin",v).isErr())return SC_IO;}'
            + ack
            + "}\n"
            f'#define STACKCHAN_CHAT_AUDIOIO_FIXTURE "ws://{args.bind}:8517/realtime-fixture"\n'
            f'#include "{(firmware / "packages/examples/chat_audioio/mod.cpp").as_posix()}"\n',
            encoding="utf-8",
        )
        subprocess.run(
            [
                sys.executable,
                str(root / "tools/mod.py"),
                "build",
                str(source),
                "-o",
                str(args.output),
            ],
            check=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Run a ChatAudioIO worker against a local WebSocket fixture"
    )
    modes = parser.add_subparsers(dest="mode", required=True)
    for name in ("build-fixture", "run"):
        mode = modes.add_parser(name)
        mode.add_argument(
            "--threshold",
            choices=["openai", "deepgram", "gemini", "hume", "eleven"],
            help="Measure the first PCM submission and the 250 ms tail",
        )
        mode.add_argument("--bind", required=True, type=private_ip)
        if name == "run":
            mode.add_argument(
                "--signal-ms",
                type=int,
                choices=[120, 800],
                default=800,
                help="Gemini, Hume and ElevenLabs signal duration",
            )
            mode.add_argument("--port", required=True)
        else:
            mode.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    (build if args.mode == "build-fixture" else run)(args)
