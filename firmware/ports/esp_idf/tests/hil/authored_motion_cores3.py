"""Check composed guest motion callbacks, pausing and resuming on the live LCD."""
import argparse
import re
import time
import serial
from esptool.reset import HardReset
from expression_cores3 import receive, reference

def check(port,oracle,moving):
    samples=set()
    deadline=time.monotonic()+7
    while time.monotonic()<deadline:
        port.write(b"proof 0 0\n")
        line=receive(port,"ui-proof:",3)
        d=dict(re.findall(r"(\w+)=([^\s]+)",line))
        if d["design"]!="3":
            continue
        lx,rx,mouth,left,right=map(float,[d[k] for k in ("lx","rx","mouth","eyeL","eyeR")])
        if moving:
            if abs(mouth-(lx+1)/2)>.0001 or lx!=rx or right!=1 or left!=(.125 if lx>0 else 1):
                continue
        elif (lx,rx,mouth,left,right)!=(0,0,0,1,1) or d["breath"]!="0":
            continue
        keys="emotion eyeL eyeR mouth breath hand handMs prop propMs effect effectMs design lx ly rx ry".split()
        oracle.stdin.write(" ".join(d[k] for k in keys)+"\n")
        oracle.stdin.flush()
        expected=oracle.stdout.readline().split()[0]
        assert int(d["crc"],16)==int(expected,16),(expected,line)
        samples.add((float(d["eyeL"]),d["crc"]))
        if not moving or (len(samples)>=5 and len({s[0] for s in samples})==2):
            return len(samples)
    raise TimeoutError(f"motion={moving}, samples={samples}")

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port",required=True)
    args=cli.parse_args()
    with reference("g++") as oracle,serial.Serial(port=None,baudrate=115200,timeout=.25) as port:
        port.port=args.port
        port.rts=port.dtr=False
        port.open()
        HardReset(port,uses_usb=True)()
        receive(port, "mod-boot: ready slot=", 40)
        for i,moving in enumerate((True,False,True)):
            if i:
                port.write(b"tap 150 120\n")
            n=check(port,oracle,moving)
            print(f"{moving=} {n} LCD poses verified",flush=True)
