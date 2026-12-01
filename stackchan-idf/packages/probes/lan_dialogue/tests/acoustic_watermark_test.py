import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from acoustic_watermark import RATE, SYMBOL, detect, overlay
from stimulus_window import CaptureGate, IgnoredCapture


class AcousticMarkTest(unittest.TestCase):
    def test_two_distinct_repetitions_survive_echo_noise_fragment_loss(self):
        code = [1, 8, 14, 3, 7, 11, 13, 0]
        rng = np.random.default_rng(13)
        original = rng.integers(-2400, 2400, 4 * RATE, dtype="<i2").tobytes()
        marked = np.frombuffer(overlay(original, code), dtype="<i2").astype(float)
        echoed = 0.25 * marked + 0.15 * np.roll(marked, 180) + rng.normal(0, 210, len(marked))
        capture = np.concatenate(
            (np.zeros(2800), echoed[3200:19000], echoed[20280:], np.zeros(2600))
        )
        metrics = detect(capture.astype("<i2").tobytes(), code)
        self.assertGreaterEqual(metrics["watermark_repeats"], 2)
        negative = [
            original,
            bytes(len(original)),
            marked[: 8 * SYMBOL].astype("<i2").tobytes(),
            marked[::-1].astype("<i2").tobytes(),
            overlay(original, [3, 0, 5, 9, 15, 4, 6, 12]),
            (5000 * np.sin(2 * np.pi * 1650 * np.arange(len(marked)) / RATE))
            .astype("<i2")
            .tobytes(),
        ]
        for pcm in negative:
            with self.assertRaises(ValueError):
                detect(pcm, code)

    def test_marked_fixture_does_not_accept_unmarked_transcript(self):
        recognizer = Mock()
        recognizer.recognize.return_value = "Question"
        fixed = SimpleNamespace(
            prompt=bytes(64000),
            manifest={
                "watermark": {"code": list(range(8)), "version": 1},
                "prompt": "Question",
                "prompt_sha256": "test",
            },
        )
        gate = CaptureGate(fixed, Path("."), recognizer)
        with patch.object(gate, "window", return_value="test"), self.assertRaises(IgnoredCapture):
            gate.recognize("peer", fixed.prompt)
        recognizer.recognize.assert_not_called()


if __name__ == "__main__":
    unittest.main()
