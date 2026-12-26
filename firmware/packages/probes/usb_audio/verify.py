"""Exercise Android USB media protocol v2 against the host test peer or COM12."""
import argparse
import json
import math
import struct
import subprocess
import time
import zlib
from collections import deque
from pathlib import Path

HEADER = struct.Struct("<HBBHHIII")
U32 = struct.Struct("<I")
CAPS = 0xb7f
ROOT = Path(__file__).resolve().parents[3]


def frame(kind=0, flags=0, stream=0, seq=0, rate=0, data=b""):
    body = HEADER.pack(0x5343, 2, kind, flags, stream, seq, rate, len(data)) + data
    return body + U32.pack(zlib.crc32(body))


class Peer:
    def __init__(self, args):
        self.buffer = bytearray()
        self.inbox = deque()
        self.sim = None
        if args.port:
            import serial
            self.serial = serial.Serial(port=None, baudrate=115200, timeout=.06)
            self.serial.dtr = self.serial.rts = False
            self.serial.port = args.port
            self.serial.open()
            self.serial.reset_input_buffer()
        else:
            self.sim = subprocess.Popen([args.peer], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def simulated(self, cmd):
        self.sim.stdin.write(cmd + "\n")
        self.sim.stdin.flush()
        response = self.sim.stdout.readline()
        if not response:
            raise RuntimeError("host test peer exited")
        self.buffer.extend(bytes.fromhex(response.strip()))

    def write(self, data):
        if self.sim:
            self.simulated(data.hex())
        else:
            self.serial.write(data)

    def receive(self, kind, flags, deadline=5):
        until = time.monotonic()+deadline
        while time.monotonic() < until:
            while len(self.buffer)>=HEADER.size:
                if self.buffer[:3]!=b"CS\x02":
                    del self.buffer[0]
                    continue
                _,_,t,f,s,q,r,n=HEADER.unpack_from(self.buffer)
                if n>4096:
                    del self.buffer[0]
                    continue
                length=HEADER.size+n
                if len(self.buffer)<length+4:
                    break
                if U32.unpack_from(self.buffer,length)[0]!=zlib.crc32(self.buffer[:length]):
                    del self.buffer[0]
                    continue
                payload=bytes(self.buffer[HEADER.size:length])
                del self.buffer[:length+4]
                if t==kind and f==flags:
                    return s,q,r,payload
                if t==0 and f==3:
                    raise RuntimeError(f"dock error {int.from_bytes(payload,'little')}, stream {s}")
            if self.sim:
                self.simulated("capture")
            else:
                self.buffer.extend(self.serial.read(max(1,self.serial.in_waiting)))
        raise TimeoutError(f"frame {kind}/{flags}")

    def close(self):
        if self.sim:
            self.sim.stdin.write("exit\n")
            self.sim.stdin.flush()
            self.sim.stdin.close()
            assert self.sim.wait(timeout=5)==0
        else:
            self.serial.close()


def verify(peer):
    hello=frame(flags=1,data=struct.pack("<II",4096,CAPS))
    broken=bytearray(hello)
    broken[-1]^=1
    peer.write(b"serial boot\r\n"+broken+hello[:5])
    peer.write(hello[5:])
    assert struct.unpack("<II",peer.receive(0,2)[3])==(4096,CAPS)
    for stream,rate in enumerate((8000,16000,24000),start=1):
        peer.write(frame(flags=32,stream=stream,rate=rate))
        s,_,r,p=peer.receive(0,33)
        assert (s,r)==(stream,rate) and U32.unpack(p)[0]>=640
        samples=[round(1600*math.sin(2*math.pi*440*i/rate)) for i in range(320)]
        pcm=struct.pack("<320h",*samples)
        if stream == 1:
            def caption(data, key=stream, hz=rate):
                peer.write(frame(flags=37, stream=key, rate=hz, data=data))

            def expect_caption(text):
                if peer.sim:
                    peer.simulated("caption")
                    assert bytes(peer.buffer) == text.encode()
                    peer.buffer.clear()

            caption(b"old", key=9)
            for invalid in (b"", b" \r\n ", b"\xed\xa0\x80", b"\xf0\x9f", b"a" * 1025):
                caption(invalid)
                assert U32.unpack(peer.receive(0,3)[3]) == (1,)
            caption(b"wrong rate", hz=24000)
            assert U32.unpack(peer.receive(0,3)[3]) == (1,)
            for _ in range(15):
                caption(b"before")
            caption(("　discard\r\n" + "猫" * 35 + "🙂　").encode())
            caption(b"overflow")
            assert U32.unpack(peer.receive(0,3)[3]) == (8,)
            expect_caption("")
        peer.write(frame(2,0,stream,0,rate,pcm))
        assert U32.unpack(peer.receive(0,33)[3])[0]==len(pcm)
        if stream == 1:
            expect_caption("猫" * 35 + "\n🙂")
            caption(b"no following samples")
        peer.write(frame(flags=34,stream=stream,rate=rate))
        assert peer.receive(0,35)[0]==stream
        if stream == 1:
            expect_caption("")
            if peer.sim:
                peer.simulated("caption-count")
                assert peer.buffer == b"\x10"
                peer.buffer.clear()
    if peer.sim:
        # Interrupt audible PCM, then deliver a delayed abort during the next stream.
        def expect_visible_caption(text):
            peer.simulated("caption")
            assert bytes(peer.buffer) == text
            peer.buffer.clear()

        for stream, label in ((41, b"before interruption"), (42, b"after resuming")):
            peer.write(frame(flags=32, stream=stream, rate=16000))
            assert peer.receive(0, 33)[0] == stream
            peer.write(frame(flags=37, stream=stream, rate=16000, data=label))
            peer.write(frame(2, 0, stream, 0, 16000, pcm))
            assert peer.receive(0, 33)[0] == stream
            expect_visible_caption(label)
            peer.write(frame(flags=36, stream=41, rate=16000))
            expect_visible_caption(b"" if stream == 41 else label)
        peer.write(frame(flags=34, stream=42, rate=16000))
        assert peer.receive(0, 35)[0] == 42
        expect_visible_caption(b"")
        print("Speaker abort cleared caption; resumed stream survived delayed abort")
    peer.write(frame(flags=32,stream=1,rate=24000))
    peer.receive(0,33)
    vector = json.loads(
        (ROOT / "vendor/stack-chan-dock/contracts/usb-cdc-v2/test-vectors.json").read_text()
    )
    golden=next(v for v in vector["validFrames"] if v["name"]=="firmware-golden-speaker-frame")
    peer.write(bytes.fromhex(golden["encodedHex"]))
    assert U32.unpack(peer.receive(0,3)[3])==(6,)
    peer.write(frame(flags=16,stream=9,rate=16000))
    assert peer.receive(0,17)[0]==9
    s,q,r,p=peer.receive(1,0)
    assert (s,q,r,len(p))==(9,0,16000,640)
    peer.write(frame(flags=18,stream=9,rate=16000))
    assert peer.receive(0,19)[0]==9
    print("HELLO/CRC recovery, three output sample rates, credit, sequence errors, mic and stop passed")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    group=parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--port")
    group.add_argument("--peer")
    peer = Peer(parser.parse_args())
    try:
        verify(peer)
    finally:
        peer.close()
