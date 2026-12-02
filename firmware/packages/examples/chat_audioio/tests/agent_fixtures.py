import base64
import io
import json
import math
import struct
import time
import wave


def measure_agent(peer, variant, signal_ms, send, wait):
    gemini = variant == "gemini"
    hume = variant == "hume"
    if gemini:
        conf = json.loads(peer.recv(timeout=8))
        assert (
            conf["setup"]["generationConfig"]["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"][
                "voiceName"
            ]
            == "marin"
        )
        peer.send('{"setupComplete":{}}')
    elif hume:
        send(peer, "chat_metadata")
        cfg = json.loads(peer.recv(timeout=8))
        assert cfg["type"] == "session_settings" and cfg["audio"]["sample_rate"] == 8000
    else:
        send(peer, "conversation_initiation_metadata")

    def mic(msg):
        if not isinstance(msg, str):
            return b""
        o = json.loads(msg)
        if gemini:
            chunks = o.get("realtimeInput", {}).get("mediaChunks", [])
            v = chunks[0]["data"] if chunks else ""
        elif hume:
            v = o.get("data", "") if o.get("type") == "audio_input" else ""
        else:
            v = o.get("user_audio_chunk", "")
        return base64.b64decode(v, validate=True)

    levels = set()
    for _ in range(5):
        raw = mic(peer.recv(timeout=6))
        assert len(raw) == 640
        levels.update(struct.unpack("<320h", raw))
    print("actual microphone", variant, "1600 samples", len(levels), "distinct levels", flush=True)
    rate = 24000 if gemini else 48000 if hume else 16000
    frames = rate * signal_ms // 1000
    pcm = struct.pack(
        f"<{frames}h", *[int(3600 * math.sin(2 * math.pi * 440 * i / rate)) for i in range(frames)]
    )
    if hume:
        with io.BytesIO() as b:
            with wave.open(b, "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(48000)
                w.writeframes(pcm)
            pcm = b.getvalue()
            assert len(pcm) == 44 + 2 * frames
    b64 = base64.b64encode(pcm).decode()
    if gemini:
        msg = {
            "serverContent": {
                "modelTurn": {
                    "parts": [{"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": b64}}]
                },
                "outputTranscription": {"text": "晴れ"},
            }
        }
        call = {
            "toolCall": {
                "functionCalls": [{"id": "g", "name": "set_emotion", "args": {"emotion": "happy"}}]
            }
        }
    elif hume:
        msg = {"type": "audio_output", "data": b64}
        call = {
            "type": "tool_call",
            "tool_call_id": "g",
            "name": "set_emotion",
            "parameters": json.dumps({"emotion": "happy"}),
        }
    else:
        msg = {"type": "audio", "audio_event": {"audio_base_64": b64}}
        call = {
            "type": "client_tool_call",
            "client_tool_call": {
                "tool_call_id": "g",
                "tool_name": "set_emotion",
                "parameters": {"emotion": "happy"},
            },
        }
    wire = json.dumps(msg, ensure_ascii=False)
    start = wire.index(b64)
    limit = rate // 2
    prefix = 44 if hume else 0
    size = ((limit + prefix + 2) // 3) * 4

    def acknowledged(timeout):
        until = time.monotonic() + timeout
        while (left := until - time.monotonic()) > 0:
            try:
                r = peer.recv(timeout=left)
            except TimeoutError:
                return False
            if isinstance(r, str) and json.loads(r).get("fixture") == "submitted":
                return True
        return False

    def segments():
        yield wire[: start + size - 4]
        assert not acknowledged(0.22), "premature PCM"
        yield wire[start + size - 4 : start + size]
        assert acknowledged(4), "no PCM before FIN"
        yield wire[start + size :]

    if signal_ms == 800:
        peer.send(segments())
    else:
        middle = len(wire) // 2
        peer.send([wire[:middle], wire[middle:]])
    if hume:
        send(peer, "assistant_message", message={"role": "assistant", "content": "晴れ"})
    if not gemini and not hume:
        send(peer, "agent_response", agent_response_event={"agent_response": "晴れ"})
    peer.send(json.dumps(call))
    until = time.monotonic() + 12
    while time.monotonic() < until:
        answer = json.loads(peer.recv(timeout=10))
        if "Emotion set to HAPPY" in json.dumps(answer):
            break
    else:
        raise AssertionError("missing emotion tool response")
    if gemini:
        peer.send('{"serverContent":{"turnComplete":true}}')
    elif hume:
        send(peer, "assistant_end")
    else:
        send(peer, "ping", ping_event={"event_id": 37})
    measured_gaps = None
    heard_pong = False
    until = time.monotonic() + 12
    while time.monotonic() < until:
        data = peer.recv(timeout=10)
        if isinstance(data, bytes):
            measured_gaps = struct.unpack("<II", data)
            continue
        if json.loads(data).get("type") == "pong":
            heard_pong = True
        if mic(data):
            break
    else:
        raise AssertionError("capture did not return")
    if not gemini and not hume:
        assert heard_pong
    peer.close(1000)
    record = wait(
        r"voice-render: lease_us=.*submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)",
        timeout=20,
    )
    submitted, mixer, peak, underruns = map(int, record.groups())
    expected = frames + rate // 4
    print(
        f"RESULT {variant} source={frames} tail={rate // 4} submitted={submitted} mixer={mixer} peak={peak} underruns={underruns}",
        flush=True,
    )
    if measured_gaps is not None:
        count, longest = measured_gaps
        assert count == underruns
        print(f"mixer_underruns={count} longest_gap_us={longest}", flush=True)
    assert submitted == expected and abs(mixer - round(expected * 48000 / rate)) <= 2 and peak > 0
