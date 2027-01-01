"""Test a constant-rate producer bound, not a claim about actual DMA timing."""
import unittest

RATE = 24000
SAMPLES = 27648
RING = 8192
SYNTHESIS_US = (3655600, 3151000)


def simulate(total, synthesis_us, initial):
    """Producer delivers blocks of up to 128 samples at constant measured rate.

    Start playback after the first block satisfying the initial threshold;
    available samples are consumed at RATE. Count missing sample-time only.
    Whole utterance delivery has no production shortage in this model.
    """
    produced = min(initial + (-initial % 128), total)
    consumed = 0
    underflow = 0
    elapsed = synthesis_us * produced // total
    fractional = 0
    while produced < total:
        next_produced = min(total, produced + 128)
        next_elapsed = synthesis_us * next_produced // total
        fractional += (next_elapsed - elapsed) * RATE
        demand, fractional = divmod(fractional, 1_000_000)
        demand = min(demand, total - consumed)
        available = produced - consumed
        delivered = min(available, demand)
        consumed += delivered
        underflow += demand - delivered
        elapsed = next_elapsed
        produced = next_produced
    consumed += total - consumed
    return consumed, underflow


class PlaybackBudgetTest(unittest.TestCase):
    def test_measured_standard_rtf_exceeds_existing_ring(self):
        for synthesis_us in SYNTHESIS_US:
            # Constant production bound; actual callback jitter can be worse.
            self.assertGreater(synthesis_us * RATE / 1_000_000, SAMPLES + RING)
            delivered, missing = simulate(SAMPLES, synthesis_us, RING)
            self.assertEqual(delivered, SAMPLES)
            self.assertGreater(missing, 0)

    def test_bounded_whole_segment_without_production_starvation(self):
        for synthesis_us in SYNTHESIS_US:
            self.assertLessEqual(SAMPLES, 262144)
            self.assertEqual(simulate(SAMPLES, synthesis_us, SAMPLES), (SAMPLES, 0))


if __name__ == "__main__":
    unittest.main()
