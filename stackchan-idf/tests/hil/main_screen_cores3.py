"""Exercise tests/main_screen_fixture/mod.cpp through the drawer, launcher, MiniApp and face."""

import argparse
import serial
from esptool.reset import HardReset
from expression_cores3 import receive

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port",required=True)
    args=cli.parse_args()
    with serial.Serial(port=None,baudrate=115200,timeout=.25) as port:
        port.port=args.port
        port.rts=port.dtr=False
        port.open()
        HardReset(port,uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)

        def tap(x,y):
            port.write(f"tap {x} {y}\n".encode())
        def shown(kind,text=None):
            while True:
                line=receive(port,"ui-lcd: presented",5)
                if f"screen={kind} " in line and (text is None or text in line):
                    print(line,flush=True)
                    return
        tap(150,120)
        shown(3,"Ready")
        tap(150,105)
        shown(3,"Hello!")
        shown(3,"Ready")
        tap(250,20)
        shown(1)
        tap(110,73)
        shown(2,"MiniApp")
        tap(100,110)
        shown(3,"Ready")
        tap(30,105)
        shown(0)
        tap(300,22)
        line=receive(port,"drawer=1",5)
        tap(235,22)
        shown(3,"Ready")
