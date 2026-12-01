"""Exercise the balloon gallery fixture through guest touch events and CoreS3 LCD transfers."""
import argparse
import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        wait_for(port, r"screen=0 bar=0", 45)

        def pixel(x, y, expected):
            port.write(f"watch {x} {y}\n".encode())
            wait_for(port, f"x={x} y={y} rgb565={expected:04x}")

        def tap():
            port.write(b"tap 125 115\n")

        pixel(90, 212, 0xffff)  # bottom-anchored original greeting
        tap()
        pixel(31, 174, 0)       # ink in 日
        pixel(30, 178, 0xffff)
        tap()
        pixel(31, 174, 0xffff)  # the replaced glyph is 音
        pixel(30, 178, 0)
        tap()
        pixel(33, 186, 0)       # explicit second row 次
        pixel(30, 186, 0xffff)
        tap()
        pixel(30, 186, 0)       # second row replaced by 了解
        tap()
        pixel(34, 199, 0)       # す on the automatic third row at a two-glyph width
        pixel(30, 201, 0xffff)
        pixel(41, 213, 0xffff)
        tap()
        pixel(41, 213, 0)
        tap()
        pixel(90, 212, 0xffff)


if __name__ == "__main__":
    main()
