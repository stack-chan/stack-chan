"""Align in-memory device microphone samples with a known laboratory stimulus."""
import numpy as np
from acoustic import normalized_match


def compare(stimulus, capture):
    kernel_n = np.arange(101)-50
    kernel = ((2*2350/16000)*np.sinc(2*2350/16000*kernel_n) -
              (2*250/16000)*np.sinc(2*250/16000*kernel_n))*np.hanning(101)
    def band(pcm):
        return np.convolve(np.frombuffer(pcm,dtype="<i2").astype(float)/32768,kernel,"same")
    ref, mic = band(stimulus), band(capture)
    n = 3200
    if min(len(ref),len(mic)) < n:
        raise ValueError("insufficient input for 200 ms analysis")
    pad = len(ref)//2
    padded = np.pad(mic,(pad,pad))
    score, where = normalized_match(padded,ref)
    reverse, _ = normalized_match(padded,ref[::-1])
    anchors = []
    for pos in range(0,len(ref)-n+1,n):
        probe = ref[pos:pos+n]
        if np.std(probe) < .03*np.std(ref):
            continue
        found, off = normalized_match(mic,probe)
        control, _ = normalized_match(mic,probe[::-1])
        anchors.append({"source_ms":pos/16,"record_ms":off/16,"correlation":round(found,3),
                        "reverse":round(control,3),"matched":bool(found>=.22 and found>=1.4*control)})
    hits = [a for a in anchors if a["matched"]]
    ratios = [(b["record_ms"]-a["record_ms"])/(b["source_ms"]-a["source_ms"])
              for i,a in enumerate(hits) for b in hits[i+1:] if b["source_ms"]-a["source_ms"]>=400]
    return {"stimulus_ms":len(ref)/16,"captured_ms":len(mic)/16,"whole_corr":round(score,3),
            "whole_reverse":round(reverse,3),"whole_offset_ms":(where-pad)/16,"anchors":anchors,
            "elapsed_capture_over_stimulus":round(float(np.median(ratios)),3) if ratios else None}
