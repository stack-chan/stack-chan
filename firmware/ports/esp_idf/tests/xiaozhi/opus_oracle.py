"""Generate a sine reply and inspect packet durations with an independent libopus."""

import ctypes as c
import ctypes.util
import json
import math
import sys


def api(name, result, arguments):
    function = getattr(opus, name)
    function.argtypes = arguments
    function.restype = result
    return function


def generate(rate, duration, count):
    status = c.c_int()
    encoder = api(
        "opus_encoder_create", c.c_void_p, [c.c_int, c.c_int, c.c_int, c.POINTER(c.c_int)]
    )(rate, 1, 2049, c.byref(status))
    if status.value or not encoder:
        raise RuntimeError("Creating Opus encoder failed")
    encode = api(
        "opus_encode", c.c_int, [c.c_void_p, c.POINTER(c.c_int16), c.c_int, c.c_void_p, c.c_int]
    )
    samples = rate * duration // 1000
    pcm = (c.c_int16 * samples)()
    packet = (c.c_ubyte * 1275)()
    output = []
    try:
        for i in range(count):
            for j in range(samples):
                pcm[j] = round(2000 * math.sin(math.tau * 440 * (i * samples + j) / rate))
            n = encode(encoder, pcm, samples, packet, 1275)
            if n <= 0:
                raise RuntimeError("Encoding failed")
            output.append(bytes(packet[:n]).hex())
        return output
    finally:
        api("opus_encoder_destroy", None, [c.c_void_p])(encoder)


def inspect(packets):
    status = c.c_int()
    decoder = api("opus_decoder_create", c.c_void_p, [c.c_int, c.c_int, c.POINTER(c.c_int)])(
        16000, 1, c.byref(status)
    )
    if status.value or not decoder:
        raise RuntimeError("Creating Opus decoder failed")
    decode = api(
        "opus_decode",
        c.c_int,
        [c.c_void_p, c.c_void_p, c.c_int, c.POINTER(c.c_int16), c.c_int, c.c_int],
    )
    pcm = (c.c_int16 * 1920)()
    samples = peak = 0
    try:
        for encoded in packets:
            packet = bytes.fromhex(encoded)
            n = decode(decoder, packet, len(packet), pcm, len(pcm), 0)
            if n != 960:
                raise ValueError("Expected 60 ms of mono 16 kHz audio")
            samples += n
            peak = max(peak, max(abs(x) for x in pcm[:n]))
        return {"packets": len(packets), "samples": samples, "peak": peak}
    finally:
        api("opus_decoder_destroy", None, [c.c_void_p])(decoder)


if __name__ == "__main__":
    opus = c.CDLL(ctypes.util.find_library("opus") or "libopus.so.0")
    print(
        json.dumps(
            generate(24000, 60, 12) if sys.argv[1] == "generate" else inspect(json.load(sys.stdin))
        )
    )
