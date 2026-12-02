import argparse
import http.client
import json
import random
import struct
import sys
import tempfile
import threading
import unittest
import wave
import zlib
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from render_fixture import Fixture, measure, sha
from stimulus_window import CaptureGate, IgnoredCapture, playback_window, result_for
from windows_provider import Handler, Service, State


class FixtureHttpTest(unittest.TestCase):
    def test_match_requires_whole_prompt_and_current_attempt(self):
        class Fixed:
            prompt = bytes(32000)
            manifest = {"prompt": "Which park?", "prompt_sha256": sha(prompt)}

            def recognize(self, capture):
                raise ValueError("anchors do not match")

        class LocalSTT:
            def recognize(self, pcm):
                if pcm == b"x" * 32000:
                    return "Which park today?"
                return "Which park"

        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            gate = CaptureGate(Fixed(), path, LocalSTT())
            with playback_window(path, Fixed(), 15) as window:
                with patch("stimulus_window.time.time", return_value=window["earliest"] + 0.1):
                    with self.assertRaises(IgnoredCapture):
                        gate.recognize("device", b"x" * 32000)
                    self.assertEqual(
                        gate.recognize("device", b"y" * 32000)[1]["match_method"],
                        "exact-transcript",
                    )
                    with self.assertRaises(IgnoredCapture):
                        gate.recognize("device", b"y" * 32000)
        rows = [
            {"kind": "dialogue_report", "report": {"ok": 0}, "attempt": "old"},
            {"kind": "transcribed", "attempt": "new"},
            {"kind": "tts_done", "attempt": "new"},
            {"kind": "dialogue_report", "report": {"ok": 1}, "attempt": "old"},
        ]
        self.assertIsNone(result_for(rows, "new")[1])
        rows.append({"kind": "dialogue_report", "report": {"ok": 1}, "attempt": "new"})
        self.assertEqual(result_for(rows, "new")[1][1], {"ok": 1})

    def test_recorded_turn(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            rng = random.Random(123)
            manifest = {"prompt": "Question", "reply": "Answer"}
            for name, count in (("prompt", 16000), ("reply", 2400)):
                pcm = struct.pack(
                    "<" + "h" * count, *(rng.randint(-9000, 9000) for _ in range(count))
                )
                with wave.open(str(path / (name + ".wav")), "wb") as w:
                    w.setparams((1, 2, 16000, 0, "NONE", "not compressed"))
                    w.writeframes(pcm)
                manifest[name + "_sha256"] = sha(pcm)
            (path / "fixture.json").write_text(json.dumps(manifest))
            fixture = Fixture(path)
            args = argparse.Namespace(
                render_fixture=path,
                keep_model_loaded=False,
                show_text=False,
                peer=None,
                modes="clean",
                evidence_dir=path,
                reazonspeech=None,
                llm="http://localhost",
            )
            with Service(("127.0.0.1", 0), Handler) as server:
                server.state = State(args)
                thread = threading.Thread(target=server.serve_forever)
                thread.start()

                def post(endpoint, data, status=200):
                    conn = http.client.HTTPConnection(*server.server_address, timeout=10)
                    try:
                        conn.request(
                            "POST", endpoint, data, {"Content-Type": "application/octet-stream"}
                        )
                        response = conn.getresponse()
                        self.assertEqual(response.status, status)
                        return response.read()
                    finally:
                        conn.close()

                try:
                    post("/transcribe", fixture.prompt, 422)
                    with playback_window(path, fixture, 15) as window:
                        expected = window["attempt"]
                        with patch(
                            "stimulus_window.time.time", return_value=window["earliest"] + 0.01
                        ):
                            post("/transcribe-reset", b"", 204)
                            post("/transcribe-part", fixture.prompt[:10000], 204)
                            self.assertEqual(
                                post("/transcribe", fixture.prompt[10000:]), b"Question"
                            )
                            post("/transcribe", fixture.prompt, 422)
                    self.assertEqual(
                        post("/respond", struct.pack("<II", 0, 8) + b"Question"), b"Answer"
                    )
                    self.assertEqual(post("/synthesize", b"Answer"), fixture.reply)
                    post("/respond", struct.pack("<II", 0, 5) + b"other", 422)
                finally:
                    server.shutdown()
                    thread.join()
            records = [
                json.loads(line) for line in (path / "events.jsonl").read_text().splitlines()
            ]
            self.assertEqual(
                [r["attempt"] for r in records if r["kind"] == "transcribed"], [expected]
            )
            self.assertEqual(
                [r["attempt"] for r in records if r["kind"] == "fixture_ignored"], [None, expected]
            )
            sent = json.loads((path / "reply-1.json").read_text())
            report = {
                "ok": 1,
                "pcm_bytes": len(fixture.reply),
                "reply_frames": 5,
                "reply_first_frame_us": 50000,
                "reply_last_frame_us": 150000,
                "reply_max_frame_gap_us": 30000,
                "first_output_us": 49000,
                "last_voiced_us": 4000,
                "underruns": 0,
                "longest_gap_us": 12000,
                "captured_frames": 16000,
                "submitted_frames": 2400,
                "output_frames": 2400,
                "output_rate": 16000,
                "turn": 1,
            }
            self.assertEqual(measure(fixture, sent, report)["fps"], 40)
            mixed = dict(report, output_rate=48000, output_frames=7200)
            self.assertEqual(measure(fixture, sent, mixed)["first_frame_after_output_ms"], 1)
            for change in (
                {"submitted_frames": 2399},
                {"output_frames": 0},
                {"output_frames": 7199},
                {"output_frames": 7201},
                {"output_rate": 0},
                {"reply_first_frame_us": 48000},
            ):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    measure(fixture, sent, mixed | change)
            self.assertEqual(sent["emitted_crc32"], zlib.crc32(fixture.reply))
            report["pcm_bytes"] -= 2
            with self.assertRaises(ValueError):
                measure(fixture, sent, report)


if __name__ == "__main__":
    unittest.main()
