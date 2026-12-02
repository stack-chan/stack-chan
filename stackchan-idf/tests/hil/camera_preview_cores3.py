"""Verify the camera-preview colorbar MOD's mosaic pixels and both return paths."""
import argparse
import re
import time

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def pixel(port,x,y):
    port.write(f"watch {x} {y}\n".encode())
    deadline=time.monotonic()+2
    while time.monotonic()<deadline:
        line=port.readline().decode(errors="replace")
        match=re.search(fr"ui-pixel: presented x={x} y={y} rgb565=([0-9a-f]+)",line)
        if match:
            return int(match[1],16)
        if re.search(r"Guru Meditation|assert failed|MOD event .* failed|\[trap\]",line):
            raise RuntimeError(line)
    raise TimeoutError(f"Missing rendered pixel at {x},{y}")


def open_preview(port):
    port.write(b"tap 254 22\n")
    wait_for(port,r"screen=1 bar=1 drawer=0 apps=1")
    port.write(b"tap 120 74\n")
    wait_for(port,r"screen=2 .*id=camera-preview")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port",required=True)
    args=parser.parse_args()
    with serial.Serial(port=None,baudrate=115200,timeout=.2) as port:
        port.port=args.port
        port.dtr=port.rts=False
        port.open()
        HardReset(port,uses_usb=True)()
        wait_for(port,r"screen=0 bar=0 drawer=0 apps=1",45)
        port.write(b"tap 100 120\n")
        wait_for(port,r"screen=0 bar=1 drawer=0 apps=1")
        open_preview(port)
        deadline=time.monotonic()+3.5
        while time.monotonic()<deadline:
            colors=[pixel(port,x,84) for x in (84,132,180,228,256)]
            if len(set(colors)) >= 3 and pixel(port,141,91)==colors[1] and pixel(port,32,84)==0:
                break
        else:
            raise AssertionError("Missing distinct GC0308 bars in the rendered preview")
        # A captured frame is released before the five-second preview timeout.
        wait_for(port,r"screen=0 bar=1 drawer=0 apps=1 active=0",8)
        open_preview(port)
        port.write(b"tap 22 22\n")
        wait_for(port,r"screen=0 bar=1 drawer=0 apps=1 active=0")
        print("Completed LCD mosaic, timed return, reopen and Back verified")


if __name__=="__main__":
    main()
