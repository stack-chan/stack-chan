"""LAN-only Live signaling peer with DTLS/SRTP Opus and an ordered SCTP channel."""

import argparse
import asyncio
import ipaddress
import json
import math
import ssl
import uuid
from array import array
from fractions import Fraction
from pathlib import Path
from unittest.mock import patch

from aiohttp import web
from aiortc import (
    AudioStreamTrack,
    RTCConfiguration,
    RTCPeerConnection,
    RTCRtpSender,
    RTCSessionDescription,
)
from aiortc.mediastreams import MediaStreamError
from av import AudioFrame, CodecContext, Packet


def local_candidates(address):
    return patch(
        "aioice.ice.get_host_addresses",
        lambda use_ipv4, use_ipv6: [str(address)] if use_ipv4 else [],
    )


class Tone(AudioStreamTrack):
    def __init__(self, frequency=733):
        super().__init__()
        self.samples = 0
        self.start = None
        self.packets = self.encode(frequency)

    @staticmethod
    def encode(frequency):
        codec = CodecContext.create("libopus", "w")
        codec.sample_rate = 48000
        codec.layout = "stereo"
        codec.format = "s16"
        codec.time_base = Fraction(1, 48000)
        codec.bit_rate = 64000
        packets = []
        for block in range(200):
            frame = AudioFrame(format="s16", layout="stereo", samples=960)
            mono = (
                [
                    int(6800 * math.sin(2 * math.pi * frequency * (block * 960 + i) / 48000))
                    for i in range(960)
                ]
                if block < 100
                else [0] * 960
            )
            pcm = array("h", (value for value in mono for _ in range(2)))
            frame.planes[0].update(pcm.tobytes())
            frame.sample_rate, frame.pts, frame.time_base = 48000, block * 960, Fraction(1, 48000)
            packets.extend(bytes(packet) for packet in codec.encode(frame))
        packets.extend(bytes(packet) for packet in codec.encode(None))
        return packets[:200]

    async def recv(self):
        clock = asyncio.get_running_loop()
        if self.start is None:
            self.start = clock.time()
        await asyncio.sleep(max(0, self.start + self.samples / 48000 - clock.time()))
        packet = Packet(self.packets[(self.samples // 960) % len(self.packets)])
        packet.pts, packet.time_base = self.samples, Fraction(1, 48000)
        self.samples += 960
        return packet


class Fixture:
    def __init__(self, allowed, delegation=None):
        self.allowed = allowed
        self.delegation = delegation
        self.delegated = 0
        self.sessions = {}
        self.observations = []

    @staticmethod
    def input_marker(samples, rate):
        def power(hz):
            coefficient = 2 * math.cos(2 * math.pi * hz / rate)
            a = b = 0.0
            for sample in samples:
                a, b = sample + coefficient * a - b, a
            return a * a + b * b - coefficient * a * b

        target = power(421)
        return target > 64 * len(samples) ** 2 and target > 5 * max(power(321), power(521))

    async def start(self, request):
        if request.remote != self.allowed or "Authorization" in request.headers:
            raise web.HTTPForbidden()
        body = await request.json()
        if body["transport"]["type"] != "webrtc" or body["session"].get("store") is not False:
            raise web.HTTPBadRequest()
        if self.delegation is not None:
            expected = {
                "none": {},
                "hosted": {
                    "delegation": {"type": "responses", "responses": {"model": "fixture-hosted"}}
                },
                "client": {"delegation": {"type": "client"}},
            }[self.delegation]
            actual = {k: v for k, v in body["session"].items() if k == "delegation"}
            if actual != expected or body["session"]["model"] != "fixture-live":
                raise web.HTTPBadRequest()
        offer = body["transport"]["sdp"]
        print("signaling offer received", flush=True)
        if "UDP/TLS/RTP/SAVPF" not in offer or "opus/48000" not in offer.lower():
            raise web.HTTPBadRequest()
        pc = RTCPeerConnection(RTCConfiguration(iceServers=[]))
        ident = uuid.uuid4().hex
        result = {
            "packets": 0,
            "input_frames": 0,
            "nonzero": 0,
            "input_marker_packets": 0,
            "output_tone_hz": 733,
            "channel": False,
            "muted": 0,
            "unmuted": 0,
        }
        self.sessions[ident] = (pc, result)

        @pc.on("connectionstatechange")
        def state_changed():
            print("rtc state", pc.connectionState, flush=True)

        async def receive(track):
            try:
                while True:
                    frame = await track.recv()
                    raw = bytes(frame.planes[0])[: frame.samples * 2 * len(frame.layout.channels)]
                    result["packets"] += 1
                    if result["packets"] == 1:
                        print("microphone frame received", flush=True)
                    result["input_frames"] += frame.samples
                    if any(raw):
                        result["nonzero"] += 1
                        mono = array("h", raw)[:: len(frame.layout.channels)]
                        if self.input_marker(mono, frame.sample_rate):
                            result["input_marker_packets"] += 1
            except MediaStreamError:
                return

        @pc.on("track")
        def track(value):
            if value.kind == "audio":
                asyncio.create_task(receive(value))

        @pc.on("datachannel")
        def channel(ch):
            if ch.label != "oai-events" or not ch.ordered:
                ch.close()
                return
            result["channel"] = True
            print("ordered channel ready", flush=True)
            ch.send(json.dumps({"type": "session.started", "session": {"id": ident}}))
            if self.delegation == "client":
                for role, end, delta in (
                    ("input", 1, "hello"),
                    ("output", 2, "welcome"),
                    ("input", 3, "later"),
                ):
                    ch.send(
                        json.dumps(
                            {
                                "type": "session." + role + "_transcript.delta",
                                "start_ms": 0,
                                "end_ms": end,
                                "delta": delta,
                            }
                        )
                    )
                for _ in range(2):
                    ch.send(
                        json.dumps(
                            {
                                "type": "session.delegation.created",
                                "offset_ms": 2,
                                "delegation": {"id": "task", "target": "client"},
                            }
                        )
                    )
            if body["session"].get("triggers"):
                source_type = "session.input_transcript.delta"
                if source_type not in {t.get("event_type") for t in body["session"]["triggers"]}:
                    return
                ch.send(
                    json.dumps({"type": source_type, "event_id": "fixture-input", "end_ms": 100})
                )
                ch.send(
                    json.dumps(
                        {
                            "type": "decision.event",
                            "source_event_type": source_type,
                            "source_event_id": "fixture-input",
                            "trigger_id": "fixture-trigger",
                            "delegation_id": None,
                            "event": {
                                "type": "decision.completed",
                                "decision": {
                                    "answers": [
                                        {"type": "choice", "name": "expression", "choice": "happy"},
                                        {"type": "choice", "name": "gesture", "choice": "none"},
                                    ]
                                },
                            },
                        }
                    )
                )
                result["decision_sent"] = True

            @ch.on("message")
            def message(data):
                if not isinstance(data, str):
                    return
                event = json.loads(data)
                if event["type"] == "session.commentary.append":
                    if (
                        event.get("delegation_id") == "task"
                        and event.get("content") == "fixture answer"
                    ):
                        result["commentary"] = result.get("commentary", 0) + 1
                    return
                if event["type"] == "session.close":
                    ch.send(json.dumps({"type": "session.closed", "reason": "client_requested"}))
                    result["closed_by_event"] = True
                    result["state_before_close"] = pc.connectionState
                    if self.delegation is not None:
                        result["delegation"] = self.delegation
                        result["model_calls"] = self.delegated
                    print(json.dumps(result), flush=True)
                    return
                for cmd, ack in [("mute", "muted"), ("unmute", "unmuted")]:
                    if event["type"] == "session.input_audio." + cmd:
                        result[ack] += 1
                        ch.send(
                            json.dumps(
                                {
                                    "type": "session.input_audio." + ack,
                                    "client_event_id": event["event_id"],
                                }
                            )
                        )

        try:
            await pc.setRemoteDescription(RTCSessionDescription(offer, "offer"))
            pc.addTrack(Tone())
            codecs = [
                c
                for c in RTCRtpSender.getCapabilities("audio").codecs
                if c.mimeType.lower() == "audio/opus"
            ]
            for tr in pc.getTransceivers():
                if tr.kind == "audio":
                    tr.setCodecPreferences(codecs)
            await pc.setLocalDescription(await pc.createAnswer())
            return web.json_response(
                {
                    "session": {"id": ident},
                    "transport": {"type": "webrtc", "sdp": pc.localDescription.sdp},
                },
                status=201,
            )
        except BaseException:
            self.sessions.pop(ident, None)
            await pc.close()
            raise

    async def hangup(self, request):
        if request.remote != self.allowed or "Authorization" in request.headers:
            raise web.HTTPForbidden()
        pair = self.sessions.pop(request.match_info["ident"], None)
        if pair is None:
            raise web.HTTPNotFound()
        pc, result = pair
        result["state_before_close"] = pc.connectionState
        await pc.close()
        self.observations.append(result)
        if not result.get("closed_by_event"):
            print(json.dumps(result), flush=True)
        return web.Response(status=200)

    async def delegate(self, request):
        if (
            self.delegation != "client"
            or request.remote != self.allowed
            or request.headers.get("Authorization") != "Bearer fixture-model"
        ):
            raise web.HTTPForbidden()
        body = await request.json()
        messages = body.get("input", [])
        if body.get("model") != "fixture-model" or [
            (m["role"], m["content"][0]["text"]) for m in messages
        ] != [("user", "hello"), ("assistant", "welcome")]:
            raise web.HTTPBadRequest()
        self.delegated += 1
        reply = {
            "id": "r",
            "status": "completed",
            "output": [
                {
                    "id": "m",
                    "role": "assistant",
                    "type": "message",
                    "phase": "final_answer",
                    "content": [{"type": "output_text", "text": "fixture answer"}],
                }
            ],
        }
        return web.Response(
            text="data: " + json.dumps({"type": "response.completed", "response": reply}) + "\n\n",
            content_type="text/event-stream",
        )

    def application(self):
        app = web.Application(client_max_size=131072)
        app.router.add_post("/v1/live/sessions", self.start)
        app.router.add_post("/v1/live/sessions/{ident}/hangup", self.hangup)
        if self.delegation == "client":
            app.router.add_post("/v1/responses", self.delegate)

        async def shutdown(_):
            for _, result in self.sessions.values():
                print(json.dumps({"unclosed": result}), flush=True)
            await asyncio.gather(*(p.close() for p, _ in self.sessions.values()))
            self.sessions.clear()

        app.on_shutdown.append(shutdown)
        return app


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
    parser.add_argument("--device", required=True, type=ipaddress.IPv4Address)
    parser.add_argument("--tls", type=Path, required=True)
    parser.add_argument("--port", type=int, default=8521)
    parser.add_argument("--delegation", choices=("none", "hosted", "client"))
    args = parser.parse_args()
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(args.tls / "server.pem", args.tls / "server-key.pem")
    tls.set_servername_callback(lambda *_: print("TLS client hello", flush=True))
    with local_candidates(args.bind):
        web.run_app(
            Fixture(str(args.device), args.delegation).application(),
            host=str(args.bind),
            port=args.port,
            ssl_context=tls,
            access_log=None,
            loop=asyncio.SelectorEventLoop(),
        )


if __name__ == "__main__":
    main()
