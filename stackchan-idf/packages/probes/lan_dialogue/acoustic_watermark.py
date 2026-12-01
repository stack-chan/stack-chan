"""Prepare an opt-in marked speaker prompt and verify its repeated two-tone code in memory."""

import argparse
import json
import secrets
import shutil
import wave
from pathlib import Path

import numpy as np

RATE = 16000
SYMBOL = 1280
HOP = 160
WINDOW = 640
LOW = np.array([1100, 1375, 1650, 1925])
HIGH = np.array([2250, 2525, 2800, 3075])


def new_code():
    while True:
        code = secrets.SystemRandom().sample(range(16), 8)
        if len({n // 4 for n in code}) == 4 and len({n % 4 for n in code}) == 4:
            return code


def checked(code):
    if (
        len(code) != 8
        or len(set(code)) != 8
        or any(type(n) is not int or not 0 <= n < 16 for n in code)
    ):
        raise ValueError("invalid eight-symbol acoustic code")
    return np.asarray(code)


def overlay(pcm, code):
    code = checked(code)
    speech = np.frombuffer(pcm, dtype="<i2")
    index = np.arange(speech.size)
    offset = index % SYMBOL
    symbol = code[(index // SYMBOL) % len(code)]
    t = offset / RATE
    edge = np.minimum(1, np.minimum(offset, SYMBOL - offset - 1) / 80)
    tones = np.sin(2 * np.pi * t * LOW[symbol // 4]) + np.sin(2 * np.pi * t * HIGH[symbol % 4])
    return np.rint(0.8 * speech + 3000 * edge * tones).astype("<i2").tobytes()


def symbols(pcm):
    samples = np.frombuffer(pcm, dtype="<i2")
    if samples.size < WINDOW:
        return np.empty(0, dtype=int)
    frames = np.lib.stride_tricks.sliding_window_view(samples, WINDOW)[::HOP]
    spectrum = np.abs(np.fft.rfft(frames * np.hanning(WINDOW), axis=1)) ** 2
    bins = np.r_[LOW, HIGH] * WINDOW // RATE
    powers = sum(spectrum[:, bins + k] for k in (-2, -1, 0, 1, 2))
    floor = np.median(spectrum[:, 36:136], axis=1) + 1
    decisions = []
    valid = np.ones(len(frames), dtype=bool)
    for band in (powers[:, :4], powers[:, 4:]):
        ranking = np.argsort(band, axis=1)
        strongest, second = np.take_along_axis(band, ranking[:, -2:], axis=1).T[::-1]
        valid &= (strongest > 2.5 * second) & (strongest > 25 * floor)
        decisions.append(ranking[:, -1])
    return np.where(valid, 4 * decisions[0] + decisions[1], -1)


def sequences(observed, code):
    hits = []
    best = 0
    for period in np.arange(6.5, 9.51, 0.5):
        offsets = np.rint(np.arange(8) * period).astype(int)
        starts = np.arange(1, len(observed) - offsets[-1] - 1)
        if not len(starts):
            continue
        positions = starts[:, None] + offsets
        found = np.zeros_like(positions, dtype=bool)
        for delta in (-1, 0, 1):
            found |= observed[positions + delta] == code
        scores = found.sum(axis=1)
        best = max(best, int(np.max(scores)))
        for start in starts[scores >= 7]:
            hits.append((int(start), int(start + offsets[-1] + period)))
    repetitions = 0
    end = -1
    for first, last in sorted(hits, key=lambda hit: hit[1]):
        if first >= end:
            repetitions += 1
            end = last
    return best, repetitions


def detect(pcm, code):
    pattern = checked(code)
    observed = symbols(pcm)
    best, repeats = sequences(observed, pattern)
    opposite = sequences(observed, pattern[::-1])[0]
    different = sequences(observed, (pattern + 5) % 16)[0]
    if repeats < 2 or max(opposite, different) >= 7:
        raise ValueError(
            f"acoustic code not confirmed (repeats={repeats}, score={best}, controls={opposite}/{different})"
        )
    return {
        "watermark_repeats": repeats,
        "watermark_score": best,
        "reverse_control": opposite,
        "different_control": different,
        "match_method": "watermark",
        "capture_frames": len(pcm) // 2,
    }


def prepare(source, output):
    from render_fixture import Fixture, sha

    fixed = Fixture(source)
    if "watermark" in fixed.manifest:
        raise ValueError("source must be the original unmarked fixture")
    code = new_code()
    pcm = overlay(fixed.prompt, code)
    info = detect(pcm, code)
    for negative in (fixed.prompt, fixed.reply):
        try:
            detect(negative, code)
        except ValueError:
            continue
        raise ValueError("unmarked reference passed the acoustic control")
    output.mkdir(parents=True, exist_ok=False)
    with wave.open(str(output / "prompt.wav"), "wb") as out:
        out.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        out.writeframes(pcm)
    shutil.copyfile(source / "reply.wav", output / "reply.wav")
    manifest = dict(
        fixed.manifest,
        watermark={"version": 1, "code": code},
        original_prompt_sha256=fixed.manifest["prompt_sha256"],
        prompt_sha256=sha(pcm),
    )
    (output / "fixture.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf8"
    )
    assert Fixture(output).reply == fixed.reply
    print(json.dumps({"prompt_sha256": sha(pcm), "reply_sha256": sha(fixed.reply), **info}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.source, args.output)
