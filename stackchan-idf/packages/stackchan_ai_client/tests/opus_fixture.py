"""Encode a 20 ms tone, or decode one Opus packet received on stdin."""

import ctypes as c
import ctypes.util
import math
import sys

opus = c.CDLL(ctypes.util.find_library("opus"))
pcm_pointer = c.POINTER(c.c_int16)
bytes_pointer = c.POINTER(c.c_ubyte)
error = c.c_int()


def encode():
    opus.opus_encoder_create.argtypes = [c.c_int, c.c_int, c.c_int, c.POINTER(c.c_int)]
    opus.opus_encoder_create.restype = c.c_void_p
    opus.opus_encode.argtypes = [c.c_void_p, pcm_pointer, c.c_int, bytes_pointer, c.c_int]
    encoder = opus.opus_encoder_create(24000, 1, 2049, c.byref(error))
    assert encoder and not error.value
    pcm = (c.c_int16 * 480)(
        *(int(12000 * math.sin(i * 2 * math.pi * 440 / 24000)) for i in range(480))
    )
    packet = (c.c_ubyte * 1275)()
    length = opus.opus_encode(encoder, pcm, 480, packet, len(packet))
    assert length > 0
    return bytes(packet[:length])


def decode(data):
    opus.opus_decoder_create.argtypes = [c.c_int, c.c_int, c.POINTER(c.c_int)]
    opus.opus_decoder_create.restype = c.c_void_p
    opus.opus_decode.argtypes = [c.c_void_p, bytes_pointer, c.c_int, pcm_pointer, c.c_int, c.c_int]
    decoder = opus.opus_decoder_create(24000, 1, c.byref(error))
    assert decoder and not error.value
    packet = (c.c_ubyte * len(data)).from_buffer_copy(data)
    pcm = (c.c_int16 * 480)()
    assert opus.opus_decode(decoder, packet, len(packet), pcm, 480, 0) == 480
    assert max(pcm) > 0
    return bytes(pcm)


if __name__ == "__main__":
    if sys.argv[1:] == ["encode"]:
        sys.stdout.buffer.write(encode())
    elif sys.argv[1:] == ["decode"]:
        sys.stdout.buffer.write(decode(sys.stdin.buffer.read()))
    else:
        sys.exit("expected encode or decode")
