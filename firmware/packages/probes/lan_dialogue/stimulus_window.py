"""Correlate an explicit Windows speaker playback with one physical microphone turn."""

import json
import threading
import time
import unicodedata
import uuid
from contextlib import contextmanager


def words(text):
    return "".join(c for c in unicodedata.normalize("NFKC", text).casefold() if c.isalnum())


@contextmanager
def playback_window(directory, fixture, timeout):
    marker = directory / "playback.json"
    token = uuid.uuid4().hex
    temporary = directory / (token + ".tmp")
    start = time.time()
    duration = len(fixture.prompt) / 32000
    record = {
        "attempt": token,
        "prompt_sha256": fixture.manifest["prompt_sha256"],
        "start": start,
        "earliest": start + duration * 0.75,
        "expires": start + duration + timeout,
    }
    temporary.write_text(json.dumps(record), encoding="utf8")
    temporary.replace(marker)
    try:
        yield record
    finally:
        marker.unlink(missing_ok=True)


class IgnoredCapture(ValueError):
    def __init__(self, reason, attempt=None):
        super().__init__(reason)
        self.attempt = attempt


class CaptureGate:
    def __init__(self, fixture, directory, recognizer):
        self.fixture = fixture
        self.marker = directory / "playback.json"
        self.recognizer = recognizer
        self.claimed = None
        self.by_peer = {}
        self.lock = threading.Lock()
        expected = words(fixture.manifest["prompt"])
        self.transcripts = {expected}
        self.watermark = fixture.manifest.get("watermark")
        if self.watermark and self.watermark.get("version") != 1:
            raise ValueError("unknown stimulus watermark version")
        if recognizer and not self.watermark:
            reference = words(recognizer.recognize(fixture.prompt))
            # Haruka pronounces these two kanji compounds identically in the fixed question.
            permitted = {expected}
            if expected == "スタックちゃん秋の公園を紹介して":
                permitted.add("スタックちゃん秋の公演を紹介して")
            if reference not in permitted:
                raise ValueError("local recognizer does not reproduce the prepared prompt text")
            self.transcripts.add(reference)

    def window(self):
        try:
            window = json.loads(self.marker.read_text(encoding="utf8"))
        except FileNotFoundError:
            raise IgnoredCapture("speaker playback is not armed") from None
        now = time.time()
        if window["prompt_sha256"] != self.fixture.manifest["prompt_sha256"]:
            raise ValueError("armed stimulus and gateway fixture differ")
        if not window["earliest"] <= now <= window["expires"]:
            raise IgnoredCapture("capture outside speaker playback window", window["attempt"])
        return window["attempt"]

    def tags(self, peer):
        with self.lock:
            return {"attempt": self.by_peer.get(peer)}

    def recognize(self, peer, capture):
        attempt = self.window()
        with self.lock:
            if self.claimed == attempt:
                raise IgnoredCapture("playback already recognized", attempt)
        try:
            if self.watermark:
                from acoustic_watermark import detect

                metrics = detect(capture, self.watermark["code"])
                text = self.fixture.manifest["prompt"]
                method = metrics.pop("match_method")
            else:
                text, metrics = self.fixture.recognize(capture)
                method = "waveform"
        except ValueError as error:
            if self.watermark:
                raise IgnoredCapture(str(error), attempt) from None
            duration_ratio = len(capture) / len(self.fixture.prompt)
            if not self.recognizer or not 0.75 <= duration_ratio <= 2.5:
                raise IgnoredCapture(str(error), attempt) from None
            transcript = self.recognizer.recognize(capture)
            text = self.fixture.manifest["prompt"]
            if words(transcript) not in self.transcripts:
                raise IgnoredCapture(
                    "local transcript differs from the prepared prompt", attempt
                ) from None
            method = "exact-transcript"
            metrics = {"capture_frames": len(capture) // 2}
        with self.lock:
            if self.window() != attempt or self.claimed == attempt:
                raise IgnoredCapture("playback window changed during recognition", attempt)
            self.claimed = attempt
            self.by_peer[peer] = attempt
        return text, dict(metrics, attempt=attempt, match_method=method)


def result_for(records, attempt):
    errors = [r for r in records if r["kind"] in ("provider_error", "invalid_request")]
    if errors:
        raise RuntimeError(str(errors[-1]))
    matching = [r for r in records if r.get("attempt") == attempt]
    recognized = next((r for r in matching if r["kind"] == "transcribed"), None)
    if not recognized:
        return None, None
    sent = next((r for r in matching if r["kind"] == "tts_done"), None)
    report = next(
        (r["report"] for r in matching if r["kind"] == "dialogue_report" and r["report"]["ok"]),
        None,
    )
    if sent and report:
        return recognized, (sent, report)
    return recognized, None
