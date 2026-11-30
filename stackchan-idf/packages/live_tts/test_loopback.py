"""Exercise live Japanese SAPI synthesis over loopback TLS with independent synthetic receiver counters."""
import argparse
import hashlib
import http.client
import ipaddress
import json
from pathlib import Path
import socket
import ssl
import tempfile
import threading
import time
from types import SimpleNamespace
import zlib

import server
from certificates import generate
from verify_server import FORMAT


def test():
    text = "こんにちは。今日は窓の外に、白い雲が見えます。散歩に出かけましょう。"
    body = text.encode("utf8")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        generate(directory, ipaddress.ip_address("127.0.0.1"))
        with socket.socket() as candidate:
            candidate.bind(("127.0.0.1",0))
            port = candidate.getsockname()[1]
        result = directory/"loopback.jsonl"
        stop = directory/"stop"
        args = SimpleNamespace(bind="127.0.0.1",port=port,directory=directory,output=result,
                               modes="clean",microphone=None,timeout=40,stop_file=stop)
        ok = []
        thread = threading.Thread(target=lambda: ok.append(server.serve(args)))
        thread.start()
        context = ssl.create_default_context(cafile=str(directory/"ca.pem"))
        def client():
            return http.client.HTTPSConnection("127.0.0.1",port,context=context,timeout=25)
        try:
            for _ in range(50):
                try:
                    c=client()
                    c.request("GET","/health")
                    assert c.getresponse().read()==b"ready"
                    c.close()
                    break
                except ConnectionRefusedError: time.sleep(.05)
            c=client()
            c.request("POST","/synthesize",body,{"Content-Type":"text/plain; charset=utf-8"})
            r=c.getresponse()
            assert r.status==200 and r.chunked and r.getheader("Content-Length") is None
            pcm=r.read()
            c.close()
            assert len(pcm)>32000 and len(pcm)%2==0 and not pcm.startswith(b"RIFF")
            crc=zlib.crc32(pcm)
            n=len(pcm)//2
            report=FORMAT.pack(len(pcm),crc,0,123,len(pcm)*1000000//32000,100,1200000,20000,n,n*3,
                               48000,0,0,0,500,0)
            c=client()
            c.request("POST","/report",report,{"Content-Type":"application/octet-stream"})
            assert c.getresponse().status==204
            c.close()
            thread.join(6)
            assert ok==[True]
            row=json.loads(result.read_text(encoding="utf8"))
            info=row["generation"]
            assert info["source_pcm_sha256"]==hashlib.sha256(pcm).hexdigest()
            assert info["request_sha256"]==hashlib.sha256(body).hexdigest() and info["sentences"]==3
            assert info["first_pcm_sent_ms"]<info["last_sentence_ms"]<info["stream_end_ms"]
            print("Loopback TLS: dynamic synthesis validated; receiver counters are simulated.")
            return pcm
        finally:
            stop.touch()
            thread.join(6)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--test-analysis",action="store_true")
    args=p.parse_args()
    pcm=test()
    if args.test_analysis:
        import numpy as np
        from speech_match import compare_speech
        from acoustic import pilot_metrics
        from verify_server import mix_pilot
        wave=np.frombuffer(pcm,dtype="<i2")/32768
        delayed=np.r_[np.zeros(16000),wave*.30,np.zeros(4800)]
        d=compare_speech(delayed,16000,pcm,False)
        assert d["speech_matched"] and d["quarters_with_matches"]>=3
        ctrl=compare_speech(delayed[::-1],16000,pcm,False)
        assert not ctrl["speech_matched"]
        wire=np.frombuffer(mix_pilot(pcm),dtype="<i2")/32768
        dp=pilot_metrics(np.r_[np.zeros(16000),wire*.30,np.zeros(4800)],len(pcm)/32)
        assert dp["reliable"] and dp["missing_blocks"]==0
        print("Synthetic delayed reference matched; reversed reference rejected; intact pilot detected.")
