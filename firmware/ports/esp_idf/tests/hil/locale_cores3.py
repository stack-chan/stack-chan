"""Verify drawer label glyphs on the LCD and translated MiniApp text in three locales."""
import argparse
from pathlib import Path
import re
import struct
import time
import serial
from esptool.reset import HardReset
from expression_cores3 import receive

LOCALES=[("言語","音量: 37.5%"),("Language","Volume: 37.5%"),("语言","音量：37.5%")]

def probes():
    data = (
        Path(__file__).resolve().parents[2] / "components/expression/drawer_font.bin"
    ).read_bytes()
    font={cp:(advance,rows) for cp,advance,*rows in struct.iter_unpack("<HB14H",data[2:])}
    masks=[]
    for label,_ in LOCALES:
        mask=set()
        x0=0
        for ch in label:
            advance,rows=font[ord(ch)]
            for y,bits in enumerate(rows):
                mask.update((x0+x,y) for x in range(advance) if bits&(1<<x))
            x0+=advance
        masks.append(mask)
    result=[]
    for i in range(3):
        unique=masks[i]-set.union(*(masks[j] for j in range(3) if j!=i))
        assert unique
        result.extend(sorted(unique)[::max(1,len(unique)//2)][:2])
    return result,masks

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port",required=True)
    args=cli.parse_args()
    points,masks=probes()
    with serial.Serial(port=None,baudrate=115200,timeout=.25) as port:
        port.port=args.port
        port.dtr=port.rts=False
        port.open()
        HardReset(port,uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)

        def tap(x,y):
            port.write(f"tap {x} {y}\n".encode())
        def screen(i):
            return receive(port,f"presented screen={i} ",5)
        seen=set()
        for _ in range(3):
            tap(250,20)
            screen(1)
            tap(120,73)
            line=screen(2)
            while "37.5%" not in line:
                line=screen(2)
            i=next(i for i,(_,message) in enumerate(LOCALES) if message in line)
            assert i not in seen
            seen.add(i)
            tap(22,22)
            screen(0)
            tap(300,22)
            receive(port,"drawer=1",5)
            for x,y in points:
                px,py=172+x,15+y
                port.write(f"watch {px} {py}\n".encode())
                line=receive(port,f"presented x={px} y={py} rgb565=",3)
                color=int(re.search("rgb565=([0-9a-fA-F]+)",line).group(1),16)
                assert color==(0xffff if (x,y) in masks[i] else 0x2125),(i,x,y,line)
            print(f"{('ja', 'en', 'zh-CN')[i]} LCD glyph probes matched", flush=True)
            tap(225,22)
            receive(port,"drawer=0",5)
            tap(150,120)
            receive(port,"ui-touch: release",5)
            time.sleep(.15)
