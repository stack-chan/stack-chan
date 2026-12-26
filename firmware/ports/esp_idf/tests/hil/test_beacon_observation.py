"""Replay beacon console events offline with the same matching rules as the HIL test."""

import re
import unittest
from types import SimpleNamespace

from beacon_pair_cores3 import observe, wait_ready


class Replay:
    def __init__(self, *lines):
        self.lines = iter(lines)
        self.port = SimpleNamespace(port="COM12")

    def wait(self, pattern, timeout):
        for line in self.lines:
            if match := re.search(pattern, line):
                return match
        raise TimeoutError


class BeaconEvidence(unittest.TestCase):
    packet = "beacon: published major=2 minor=2"
    silent = "ui-audio: gain=6 volume=10 submitted=13200 output=0 underruns=0 discarded=0"
    played = silent.replace("output=0", "output=26400")

    def check(self, *lines):
        return observe(Replay(*lines), "published", 2, 2, True)

    def test_either_event_order(self):
        self.assertEqual(self.check(self.packet, self.played), [])
        self.assertEqual(self.check(self.played, self.packet), [])

    def test_silent_mixer_with_publication(self):
        self.assertEqual(
            self.check(self.packet, self.silent),
            ["COM12 mixer major=2 minor=2: [(13200, 0, 0, 0)]"],
        )

    def test_multiple_reports_cannot_hide_silence(self):
        for lines in (
            (self.silent, self.played, self.packet),
            (self.packet, self.silent, self.played),
            (self.played, self.packet, self.silent),
        ):
            with self.subTest(lines=lines):
                faults = self.check(*lines)
                self.assertEqual(len(faults), 1)
                self.assertIn("(13200, 0, 0, 0)", faults[0])

    def test_missing_audio_with_publication(self):
        self.assertEqual(self.check(self.packet), ["COM12 mixer major=2 minor=2: []"])

    def test_missing_publication_with_audio(self):
        self.assertEqual(self.check(self.played), ["COM12 published: expected (2, 2), saw []"])

    def test_repeat_during_playback(self):
        self.assertEqual(len(self.check(self.packet, self.packet, self.played)), 1)

    def test_no_boot_marker(self):
        with self.assertRaisesRegex(TimeoutError, "COM12 advertiser: no MOD ready"):
            wait_ready(Replay(), "advertiser")


if __name__ == "__main__":
    unittest.main()
