import asyncio
import json
import math
import unittest
from array import array

from aiohttp.test_utils import TestClient, TestServer
from aiortc import RTCConfiguration, RTCPeerConnection, RTCSessionDescription
from peer_fixture import Fixture, Tone, local_candidates


class Loopback(unittest.IsolatedAsyncioTestCase):
    loop_factory = asyncio.SelectorEventLoop

    def test_microphone_marker_rejects_silence_and_device_tone(self):
        for hz, expected in ((0, False), (421, True), (733, False)):
            samples = [int(1000 * math.sin(2 * math.pi * hz * n / 48000)) for n in range(960)]
            self.assertEqual(Fixture.input_marker(samples, 48000), expected)

    async def test_negotiated_media_channel_and_hangup(self):
        self.enterContext(local_candidates("127.0.0.1"))
        fixture = Fixture("127.0.0.1")
        pc = RTCPeerConnection(RTCConfiguration(iceServers=[]))
        self.addAsyncCleanup(pc.close)
        microphone = Tone(421)
        pc.addTrack(microphone)
        channel = pc.createDataChannel("oai-events", ordered=True)
        opened = asyncio.Event()
        channel.on("open", opened.set)
        replies = asyncio.Queue()
        channel.on("message", replies.put_nowait)
        audio = asyncio.Queue()
        pc.on("track", audio.put_nowait)
        async with TestClient(TestServer(fixture.application())) as server:
            await pc.setLocalDescription(await pc.createOffer())
            request = {
                "session": {"store": False},
                "transport": {"type": "webrtc", "sdp": pc.localDescription.sdp},
            }
            endpoint = "/v1/live/sessions"
            denied = await server.post(endpoint, json=request, headers={"Authorization": "test"})
            self.assertEqual(denied.status, 403)
            response = await server.post(endpoint, json=request)
            self.assertEqual(response.status, 201)
            answer = await response.json()
            await pc.setRemoteDescription(
                RTCSessionDescription(answer["transport"]["sdp"], "answer")
            )
            await asyncio.wait_for(opened.wait(), 12)
            downstream = await asyncio.wait_for(audio.get(), 3)
            started = json.loads(await asyncio.wait_for(replies.get(), 2))
            self.assertEqual(started, {"type": "session.started", "session": answer["session"]})
            for cmd in ("mute", "unmute"):
                channel.send(json.dumps({"type": "session.input_audio." + cmd, "event_id": cmd}))
                ack = json.loads(await asyncio.wait_for(replies.get(), 2))
                self.assertEqual(
                    ack, {"type": "session.input_audio." + cmd + "d", "client_event_id": cmd}
                )
            samples = array("h")
            for _ in range(15):
                frame = await asyncio.wait_for(downstream.recv(), 2)
                channels = len(frame.layout.channels)
                block = array("h", bytes(frame.planes[0])[: frame.samples * channels * 2])
                samples.extend(block[::channels])
            samples = samples[4800:]
            crossings = sum(a <= 0 < b for a, b in zip(samples, samples[1:], strict=False))
            self.assertAlmostEqual(crossings * frame.sample_rate / len(samples), 733, delta=8)
            channel.send('{"type":"session.close"}')
            finished = json.loads(await asyncio.wait_for(replies.get(), 2))
            self.assertEqual(finished["type"], "session.closed")
            closed = await server.post(endpoint + "/" + answer["session"]["id"] + "/hangup")
            self.assertEqual(closed.status, 200)
            self.assertFalse(fixture.sessions)
            (result,) = fixture.observations
            self.assertEqual(result["state_before_close"], "connected")
            self.assertTrue(result["closed_by_event"])
            self.assertTrue(result["channel"])
            self.assertGreater(result["nonzero"], 4)
            self.assertGreater(result["input_marker_packets"], 4)
            self.assertEqual((result["muted"], result["unmuted"]), (1, 1))


if __name__ == "__main__":
    unittest.main()
