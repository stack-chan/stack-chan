"""Summarize a RAM-only microphone capture against its generated Japanese utterance."""
import numpy as np
from acoustic import normalized_match


def compare_speech(samples, rate, pcm, pilot):
    reference = np.frombuffer(pcm, dtype="<i2").astype(float) / 32768
    recorded = np.interp(np.arange(0, len(samples)-1, rate/16000), np.arange(len(samples)), samples)
    # Use the same speech band for clean and pilot trials. This rejects the 2800 Hz pilot.
    n = np.arange(101)-50
    kernel = ((2*2350/16000)*np.sinc(2*2350/16000*n) - (2*250/16000)*np.sinc(2*250/16000*n))*np.hanning(101)
    ref = np.convolve(reference, kernel, "same")
    mic = np.convolve(recorded, kernel, "same")
    def envelope(x):
        frames = x[:len(x)//320*320].reshape(-1, 320)
        rms = np.sqrt(np.mean(frames**2, axis=1))
        # Relative log-envelope, with pauses clipped below -40 dB from the loud decile.
        return np.log(np.maximum(rms, max(.00001,float(np.quantile(rms,.90))*.01)))
    re, me = envelope(ref), envelope(mic)
    score, lag = normalized_match(me, re)
    reverse, _ = normalized_match(me, re[::-1])
    pieces = []
    anchors = min(16, len(ref)//4000)
    for indices in np.array_split(np.arange(len(ref)//4000), anchors):
        if not len(indices): continue
        best = max(indices, key=lambda i: np.std(ref[i*4000:(i+1)*4000]))
        pos = int(best)*4000
        probe = ref[pos:pos+4000]
        if np.std(probe) < .001: continue
        expected = lag*320 + pos
        left, right = max(0, expected-16000), min(len(mic), expected+20000)
        found, offset = normalized_match(mic[left:right], probe)
        control, _ = normalized_match(mic[left:right], probe[::-1])
        pieces.append({"source_ms":pos//16, "microphone_ms":round((left+offset)/16,1),
                       "correlation":round(found,3), "reversed_control":round(control,3),
                       "matched":bool(found>=.22 and found>=1.4*control)})
    hits = [p for p in pieces if p["matched"]]
    quartiles = {min(3, int(4*p["source_ms"]/(len(ref)/16))) for p in hits}
    voiced = re > np.quantile(re,.55)
    quiet = re < np.quantile(re,.20)
    aligned = me[lag:lag+len(re)]
    separation = None
    if len(aligned)==len(re) and np.any(voiced) and np.any(quiet):
        separation = round(float((np.median(aligned[voiced])-np.median(aligned[quiet]))*20/np.log(10)),1)
    return {"sampled_seconds":round(len(samples)/rate,3), "mic_peak":round(float(np.max(np.abs(samples))),5),
            "speech_band_hz":[250,2350], "envelope_resolution_ms":20,
            "speech_envelope_correlation":round(score,4),"reversed_envelope_control":round(reverse,4),
            "envelope_lag_ms":lag*20, "voiced_vs_quiet_mic_db":separation,
            "template_anchors":pieces, "matched_anchor_ms":250*len(hits), "quarters_with_matches":len(quartiles),
            "speech_matched":bool(score>=.60 and score-reverse>=.15 and len(quartiles)>=3)}
