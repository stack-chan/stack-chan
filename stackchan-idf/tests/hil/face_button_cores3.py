"""Compare the LCD-bound face button to the original 144 x 40 Piu rectangle."""

import argparse
import time

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset


def run(port_name):
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as port:
        port.port = port_name
        port.rts = port.dtr = False
        port.open()
        console = Console(port)
        HardReset(port, uses_usb=True)()
        console.wait(r"mod-boot: ready slot=mod_[ab] generation=\d+", 45)

        def frame(pressed):
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                console.send("proof 0 0")
                output = console.wait(r"ui-button: crc=([0-9a-f]+) pixels=(\d+) pressed=(\d)")
                emotion = console.wait(r"ui-proof: crc=[0-9a-f]+ emotion=(\d+)")
                if int(output[3]) == pressed and int(emotion[1]) == (3 if pressed else 0):
                    expected = 0x431A5F2D if pressed else 0x2371FD37
                    assert int(output[1], 16) == expected and int(output[2]) == 5760
                    print(
                        f"pressed={pressed} original={expected:08x} LCD={output[1]} pixels={output[2]} emotion={emotion[1]}",
                        flush=True,
                    )
                    return
            raise AssertionError("Button highlight and MOD input did not converge")

        frame(False)
        console.pixel(141, 182, 0xFFFF)
        console.send("down 100 180")
        frame(True)
        console.send("move 10 230")
        frame(True)
        console.send("up 10 230")
        frame(False)
        console.send("tap 40 130")
        frame(False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    run(parser.parse_args().port)
