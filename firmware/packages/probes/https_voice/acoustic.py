"""Opt-in, RAM-only microphone capture synchronized to an HTTP audio response."""
import threading

PILOT_HZ = 2800
WINDOW_MS = 20


def pilot_metrics(signal, expected_ms=3000):
    import numpy as np
    n = 16 * WINDOW_MS
    blocks = signal[:len(signal)//n*n].reshape(-1, n)
    if len(blocks) < 12:
        return {"reliable": False, "reason": "capture too short"}
    window = np.hanning(n)
    spectrum = np.abs(np.fft.rfft(blocks * window, axis=1)) * (2 / sum(window))
    center = PILOT_HZ * n // 16000
    carrier = spectrum[:, center]
    nearby = np.median(spectrum[:, [center+i for i in (-7,-5,-3,3,5,7)]], axis=1)
    # The first 120 ms precede the HTTP response. The server captures an
    # additional 120 ms after the device reports its completed playout.
    baseline = max(1e-6, float(np.quantile(np.r_[carrier[:6], carrier[-6:]], .95)))
    audible = max(baseline, float(np.quantile(carrier, .75)))
    threshold = max(4 * baseline, audible * .20)
    present = (carrier > threshold) & (carrier > 2 * np.maximum(1e-7, nearby))
    sustained = np.flatnonzero(np.convolve(present.astype(int), np.ones(3, dtype=int), "valid") == 3)
    result = {"frequency_hz": PILOT_HZ, "resolution_ms": WINDOW_MS, "baseline_amp": round(baseline,6),
              "typical_amp": round(audible,6), "ambient_margin_db": round(20*np.log10(audible/baseline),1)}
    if not len(sustained):
        return {**result, "reliable": False, "reason": "no sustained carrier above ambient and neighboring bands"}
    first, last = int(sustained[0]), int(sustained[-1]+3)
    span = slice(first, last)
    # A noisy block can hide the carrier. Keep it separate from a quiet
    # block with a missing carrier, even when both fail the presence test.
    absent = (~present[span]) & (carrier[span] <= threshold) & (nearby[span] <= audible * .25)
    uncertain = (~present[span]) & ~absent
    longest = streak = 0
    for missing in absent:
        streak = streak+1 if missing else 0
        longest = max(longest, streak)
    reasons = []
    if first < 6 or len(blocks)-last < 6:
        reasons.append("insufficient quiet edge coverage")
    if (last-first)*WINDOW_MS < expected_ms-2*WINDOW_MS:
        reasons.append("detected span shorter than fixture")
    if audible < 6*baseline:
        reasons.append("carrier too close to ambient")
    if np.median(carrier[span]/np.maximum(nearby[span], 1e-7)) < 4:
        reasons.append("insufficient narrowband contrast")
    if np.any(uncertain):
        reasons.append("one or more blocks masked by nearby sound")
    return {**result, "onset_ms": first*WINDOW_MS, "span_ms": (last-first)*WINDOW_MS,
            "present_blocks": int(np.sum(present[span])), "missing_blocks": int(np.sum(absent)),
            "longest_missing_ms": longest*WINDOW_MS, "unresolved_blocks": int(np.sum(uncertain)),
            "reliable": not reasons, "reason": "; ".join(reasons)}


def normalized_match(signal, reference):
    import numpy as np
    reference = reference - np.mean(reference)
    length = len(reference)
    if length > len(signal) or not np.any(reference):
        return 0.0, 0
    nfft = 1 << (len(signal) + length - 2).bit_length()
    corr = np.fft.irfft(np.fft.rfft(signal, nfft) * np.fft.rfft(reference[::-1], nfft), nfft)
    corr = corr[length-1:len(signal)]
    total = np.r_[0., np.cumsum(signal)]
    square = np.r_[0., np.cumsum(signal * signal)]
    variance = square[length:] - square[:-length] - (total[length:]-total[:-length])**2 / length
    corr /= np.sqrt(np.maximum(variance * np.dot(reference, reference), 1e-20))
    peak = int(np.argmax(np.abs(corr)))
    return float(abs(corr[peak])), peak


def compare(samples, sample_rate, pcm, pilot=False):
    import numpy as np
    recorded = np.interp(np.arange(0, len(samples)-1, sample_rate/16000), np.arange(len(samples)), samples)
    reference = np.frombuffer(pcm, dtype="<i2").astype(float) / 32768
    microphone_peak = float(np.max(np.abs(samples), initial=0))
    if pilot:
        # Remove the pilot on both sides before testing spoken-waveform
        # identity. The independent dropout detector still uses raw samples.
        def notch(x):
            f = np.fft.rfftfreq(len(x), 1/16000)
            gain = np.clip((np.abs(f-PILOT_HZ)-80)/40, 0, 1)
            return np.fft.irfft(np.fft.rfft(x)*gain, len(x))
        reference, recorded = notch(reference), notch(recorded)
    corr, lag = normalized_match(recorded, reference)
    reverse, _ = normalized_match(recorded, reference[::-1])
    matches = []
    fragments = []
    previous = -4000
    for start in range(0, len(reference) - 3999, 4000):
        window = reference[start:start+4000]
        if np.max(np.abs(window)) < 0.01:
            continue
        left = max(0, lag+start-240)
        right = min(len(recorded), lag+start+4240)
        score, _ = normalized_match(recorded[left:right], window)
        matches.append(score)
        # Find the next fragment without assuming that a network stall kept
        # the microphone clock aligned to the original continuous recording.
        search_start = max(0, previous + 4000 - 160)
        search = recorded[search_start:]
        best, position = normalized_match(search, window)
        control, _ = normalized_match(search, window[::-1])
        if best >= 0.25 and best >= 1.5*control:
            previous = search_start + position
            fragments.append({"source_ms": round(start/16, 1), "microphone_ms": round(previous/16, 1),
                              "correlation": round(best, 4), "reversed_control": round(control, 4)})
    return {"sampled_seconds": round(len(samples)/sample_rate, 3),
            "mic_peak": round(microphone_peak, 6), "speech_notch_hz": PILOT_HZ if pilot else None,
            "speech_correlation": round(corr, 4), "reversed_control": round(reverse, 4),
            "lag_ms": round(lag/16, 1), "aligned_quarter_second_correlations": [round(x, 3) for x in matches],
            "ordered_fragment_matches": fragments, "matched_fragment_ms": len(fragments)*250,
            "matched": bool(corr >= 0.12 and corr >= 2*reverse and sum(s >= 0.15 for s in matches) >= 2)}


class Capture:
    def __init__(self, device, max_seconds=7):
        import sounddevice as sd
        import numpy as np
        apis = sd.query_hostapis()
        preferences = {"Windows WASAPI": 0, "MME": 1, "Windows DirectSound": 2}
        devices = sd.query_devices()
        if str(device).isdigit():
            candidates = [int(device)]
        else:
            candidates = [i for i,d in enumerate(devices) if d["max_input_channels"] and
                          "microphone" in d["name"].lower() and device.lower() in d["name"].lower()]
            candidates.sort(key=lambda i: preferences.get(apis[devices[i]["hostapi"]]["name"], 3))
        errors = []
        ready = threading.Event()
        def record(indata, frames, _, status):
            n = min(frames, len(self.data)-self.count)
            self.data[self.count:self.count+n] = indata[:n, 0]
            self.count += n
            ready.set()
            if self.count == len(self.data):
                raise sd.CallbackStop()
        for index in candidates:
            info = devices[index]
            self.source = f'{info["name"]} ({apis[info["hostapi"]]["name"]})'
            self.rate = int(info["default_samplerate"])
            self.data = np.zeros(self.rate * max_seconds, dtype=np.float32)
            self.count = 0
            ready.clear()
            self.stream = None
            try:
                self.stream = sd.InputStream(device=index, samplerate=self.rate, channels=1,
                                             dtype="float32", callback=record)
                self.stream.start()
                if ready.wait(0.7):
                    return
                errors.append(f"{self.source}: no input callbacks")
            except Exception as err:
                errors.append(f"{self.source}: {err}")
            if self.stream is not None:
                self.stream.abort()
                self.stream.close()
            self.data.fill(0)
        raise RuntimeError("; ".join(errors) or f"no microphone matching {device!r}")

    def finish(self, pcm, pilot=False, analyze=compare):
        self.stream.stop()
        self.stream.close()
        try:
            samples = self.data[:self.count]
            result = {"source": self.source, "sample_rate": self.rate, "sample_count": self.count,
                      **analyze(samples, self.rate, pcm, pilot)}
            if pilot:
                import numpy as np
                mono = np.interp(np.arange(0, len(samples)-1, self.rate/16000), np.arange(len(samples)), samples)
                result["pilot"] = pilot_metrics(mono, len(pcm)/32)
            return result
        finally:
            self.data.fill(0)
