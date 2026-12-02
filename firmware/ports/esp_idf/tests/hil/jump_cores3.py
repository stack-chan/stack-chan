"""Launch JUMP and verify sprite pixels in the frames transferred to the CoreS3 LCD."""
import argparse

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        wait_for(port, r"screen=0 bar=0 drawer=0 apps=2", 45)

        def check(command, expected):
            port.write((command + "\n").encode("ascii"))
            wait_for(port, expected)

        check("tap 100 120", r"screen=0 bar=1 drawer=0 apps=2")
        check("tap 254 22", r"screen=1 bar=1 drawer=0 apps=2")
        check("tap 130 118", r"screen=2 .*id=sample\.stackchan-jump")
        check("watch 64 206", r"x=64 y=206 rgb565=6312")
        check("watch 64 151", r"x=64 y=151 rgb565=f79b")
        check("down 118 135", r"x=64 y=151 rgb565=6312")
        check("watch 64 206", r"x=64 y=206 rgb565=f79b")
        port.write(b"up 118 135\n")
        wait_for(port, r"x=64 y=206 rgb565=6312")
        # Wait for the obstacle to cross the screen and for the collision panel.
        check("watch 110 125", r"x=110 y=125 rgb565=2987")
        check("tap 300 190", r"x=110 y=125 rgb565=f79b")
        check("watch 64 151", r"x=64 y=151 rgb565=f79b")
        check("tap 300 190", r"x=64 y=151 rgb565=6312")
        # Jump again when the first cactus reaches the player, then verify the score.
        check("watch 107 217", r"x=107 y=217 rgb565=3bc8")
        port.write(b"tap 118 135\n")
        check("watch 306 56", r"x=306 y=56 rgb565=f79b")
        check("tap 22 22", r"screen=0 bar=1 drawer=0 apps=2 active=0")
        wait_for(port, r"screen=0 bar=0 drawer=0 apps=2", 10)
        check("tap 100 120", r"screen=0 bar=1 drawer=0 apps=2")
        for x, y in [(248, 16), (258, 16), (248, 26), (258, 26)]:
            check(f"watch {x} {y}", f"x={x} y={y} rgb565=ffff")
        check("tap 254 22", r"screen=1 bar=1 drawer=0 apps=2")
        check("tap 130 74", r"screen=2 .*id=conversation-info view=会話回数")
        check("tap 22 22", r"screen=0 bar=1 drawer=0 apps=2 active=0")


if __name__ == "__main__":
    main()
