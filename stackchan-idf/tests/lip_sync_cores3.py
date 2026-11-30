"""Compare lip-sync LCD frames during quiet and a short tone played on the Windows speaker."""
import argparse
from array import array
import math
from pathlib import Path
import re
import tempfile
import time
import wave
import winsound

import serial
from esptool.reset import HardReset
from expression_cores3 import receive


def levels(port, seconds):
    samples = []
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        port.write(b"proof 0 0\n")
        frame = receive(port, "ui-proof:", 4)
        samples.append(float(re.search(r"\bmouth=([0-9.]+)", frame)[1]))
    return samples


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    args = cli.parse_args()
    with tempfile.TemporaryDirectory() as tmp, serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        tone = Path(tmp) / "tone.wav"
        rate = 16000
        with wave.open(str(tone), "wb") as out:
            out.setparams((1, 2, rate, 0, "NONE", ""))
            out.writeframes(array("h", (round(7500 * math.sin(i * 2 * math.pi * 540 / rate))
                                        for i in range(rate * 3))).tobytes())
        port.port = args.port
        port.rts = port.dtr = False
        port.open()
        HardReset(port, uses_usb=True)()
        receive(port, "Starting installed MOD", 45)
        before = levels(port, 2)
        winsound.PlaySound(str(tone), winsound.SND_FILENAME | winsound.SND_ASYNC)
        try:
            during = levels(port, 2.5)
        finally:
            winsound.PlaySound(None, 0)
        after = levels(port, 2)
        low, high, returned = (sorted(values)[len(values)//2] for values in (before, during, after))
        print(f"Median mouth opening: quiet {low:.3f}, tone {high:.3f}, quiet again {returned:.3f}")
        assert high > max(low, returned) + .1, "The tone did not produce a distinct mouth opening"


if __name__ == "__main__":
    main()
