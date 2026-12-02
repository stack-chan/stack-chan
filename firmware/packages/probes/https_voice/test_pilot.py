"""Check the 20 ms pilot detector with intact audio, known gaps and ambient noise."""
import argparse
from pathlib import Path
import numpy as np
from acoustic import pilot_metrics
from verify_server import mix_pilot, speech


def run(wav):
    fixture = np.frombuffer(mix_pilot(speech(wav)), dtype="<i2").astype(float) / 32768
    rng = np.random.default_rng(3)
    for gap_ms in (0, 40):
        for phase in (0, 80, 160, 240):
            samples = fixture * .33
            start = 16000 + phase
            samples[start:start + 16*gap_ms] = 0
            captured = np.r_[np.zeros(3200), samples, np.zeros(3200)]
            captured += rng.normal(0, .0001, len(captured))
            report = pilot_metrics(captured)
            if not report["reliable"] or abs(report["longest_missing_ms"]-gap_ms) > 20:
                raise AssertionError((gap_ms, phase, report))
            if gap_ms == 0 and report["missing_blocks"]:
                raise AssertionError(report)
    if pilot_metrics(rng.normal(0, .01, 56000))["reliable"]:
        raise AssertionError("noise-only recording accepted")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wav", type=Path)
    run(parser.parse_args().wav)
