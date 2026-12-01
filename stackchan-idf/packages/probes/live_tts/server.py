"""Synthesize each posted Japanese utterance with Windows SAPI and stream a single chunked HTTPS response."""
import argparse
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import re
import ssl
import struct
import subprocess
import sys
import time
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "https_voice"))
from verify_server import FORMAT, mix_pilot, summarize_counts

HEADER = struct.Struct("<Iq")
MAX_BYTES = 120 * 32000
VOICE = "Microsoft Haruka Desktop - Japanese"


def sentences(text):
    if not text.strip() or "\x00" in text:
        raise ValueError("empty or binary text")
    parts = [s.strip() for s in re.findall(r"[^。！？!?\n]+[。！？!?]*|[。！？!?]+", text) if s.strip()]
    return [part[start:start+100] for part in parts for start in range(0, len(part), 100)]


def synthesize(parts):
    # The worker starts after this request. Each sentence is written as raw
    # PCM to the bounded pipe. It can synthesize the next while we transmit.
    proc = subprocess.Popen(["powershell.exe","-NoProfile","-NonInteractive","-File", str(HERE/"haruka.ps1")],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        proc.stdin.write(json.dumps(parts,ensure_ascii=True).encode("ascii"))
        proc.stdin.close()
        total = 0
        for _ in parts:
            header = proc.stdout.read(HEADER.size)
            if len(header) != HEADER.size:
                raise RuntimeError("Haruka failed to generate a sentence")
            length, ready_ms = HEADER.unpack(header)
            if not length or length%2 or total+length > MAX_BYTES:
                raise ValueError("generated audio exceeds 120-second limit or has invalid format")
            pcm = proc.stdout.read(length)
            if len(pcm) != length:
                raise RuntimeError("incomplete synthesizer output")
            total += length
            yield pcm, ready_ms
        if proc.wait(timeout=5):
            raise RuntimeError("synthesis worker stopped with an error")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        proc.stdout.close()
        proc.stderr.close()


def serve(args):
    sequence = args.modes.split(",")
    if any(m not in ("clean","pilot") for m in sequence):
        raise ValueError("modes must be clean or pilot")
    reports = []
    current = {}
    def emit(data, path):
        print(json.dumps(data, ensure_ascii=True),flush=True)
        if path:
            with path.open("a",encoding="utf8") as f: f.write(json.dumps(data,ensure_ascii=True)+"\n")
    def finish_audio():
        capture = current.pop("capture", None)
        if capture:
            try:
                from speech_match import compare_speech
                current["acoustic"] = capture.finish(current["reference"],current["pilot"],compare_speech)
            except Exception as e:
                current["acoustic"] = {"error":str(e)}
    def orphan():
        if not current: return
        finish_audio()
        emit({"kind":"incomplete_trial","generation":current["info"],"acoustic":current.get("acoustic")},
             args.output.with_suffix(".incomplete.jsonl") if args.output else None)
        current.clear()
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def reply(self, status, message=b""):
            self.send_response(status)
            self.send_header("Content-Length",str(len(message)))
            self.send_header("Connection","close")
            self.end_headers()
            self.close_connection = True
            if message: self.wfile.write(message)
        def do_GET(self):
            return self.reply(200,b"ready") if self.path=="/health" else self.reply(404)
        def do_POST(self):
            self.connection.settimeout(15)
            try: length = int(self.headers.get("Content-Length",-1))
            except ValueError: return self.reply(400)
            if self.path=="/report":
                if length!=FORMAT.size or not current or not current.get("complete"):
                    return self.reply(422)
                report = self.rfile.read(length)
                if len(report)!=length: return self.reply(400)
                if current.get("capture"): time.sleep(.16)
                finish_audio()
                result = summarize_counts(report,current["sent"],current["crc"])
                result.update(trial=len(reports)+1, generation=current["info"], acoustic=current.get("acoustic"))
                emit(result,args.output)
                reports.append(result)
                current.clear()
                return self.reply(204 if len(reports)==len(sequence) else 202)
            if self.path!="/synthesize": return self.reply(404)
            if not 1 <= length <= 4096 or self.headers.get_content_type()!="text/plain":
                return self.reply(400)
            raw = self.rfile.read(length)
            try:
                text = raw.decode("utf-8", errors="strict")
                parts = sentences(text)
                if not parts: raise ValueError("no sentences")
            except ValueError:
                return self.reply(400)
            orphan()
            mode = sequence[len(reports)]
            start = time.monotonic()
            wall = time.time_ns() // 1000000
            info = {"engine":VOICE, "mode":mode, "text_characters":len(text),"text_utf8_bytes":len(raw),
                    "request_sha256":hashlib.sha256(raw).hexdigest(),"sentences":len(parts),
                    "tls":self.connection.version(),"peer":self.client_address[0],"http":"chunked",
                    "request_epoch_ms":wall,"write_bytes":3200,"prefill_bytes":8000,"bytes_per_second":32000,
                    "sentence_ready_ms":[]}
            current.update(info=info,reference=bytearray(),sent=0,crc=0,pilot=mode=="pilot",complete=False)
            if args.microphone:
                try:
                    from acoustic import Capture
                    current["capture"] = Capture(args.microphone,max_seconds=127)
                    time.sleep(.16)
                except Exception as e:
                    current["acoustic"] = {"error":str(e)}
            self.send_response(200)
            self.send_header("Content-Type","application/octet-stream")
            self.send_header("Transfer-Encoding","chunked")
            self.send_header("Connection","close")
            self.end_headers()
            self.close_connection = True
            first = None
            def send(chunk):
                nonlocal first
                if first is None:
                    first = time.monotonic()
                    info["first_pcm_sent_ms"] = round(1000*(first-start),2)
                else:
                    due = first + max(0,current["sent"]+len(chunk)-8000)/32000
                    time.sleep(max(0,due-time.monotonic()))
                self.wfile.write(f"{len(chunk):x}\r\n".encode("ascii")+chunk+b"\r\n")
                current["sent"] += len(chunk)
                current["crc"] = zlib.crc32(chunk,current["crc"])
            pending = bytearray()
            try:
                for pcm,ready in synthesize(parts):
                    info["sentence_ready_ms"].append(ready-wall)
                    offset = len(current["reference"])//2
                    current["reference"].extend(pcm)
                    pending.extend(mix_pilot(pcm,offset) if current["pilot"] else pcm)
                    needed = 3200 if first is not None else 8000
                    while len(pending)>=needed:
                        send(bytes(pending[:needed]))
                        del pending[:needed]
                        needed = 3200
                if pending: send(bytes(pending))
                self.wfile.write(b"0\r\n\r\n")
                current["complete"] = True
                current["deadline"] = time.monotonic()+8
                info.update(first_sentence_ms=info["sentence_ready_ms"][0],last_sentence_ms=info["sentence_ready_ms"][-1],
                            stream_end_ms=round((time.monotonic()-start)*1000,2),
                            source_pcm_sha256=hashlib.sha256(current["reference"]).hexdigest(),
                            generated_ms=len(current["reference"])/32, emitted_crc32=current["crc"])
                print(json.dumps({"kind":"synthesized","generation":info}),flush=True)
            except (OSError,RuntimeError,ValueError) as e:
                info["error"] = str(e)
                orphan()
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.minimum_version = ssl.TLSVersion.TLSv1_2
    tls.load_cert_chain(args.directory/"server.pem",args.directory/"server-key.pem")
    with HTTPServer((args.bind,args.port),Handler) as server:
        server.socket = tls.wrap_socket(server.socket,server_side=True)
        server.timeout = .5
        print(json.dumps({"listening":f"https://{args.bind}:{args.port}","modes":sequence,"engine":VOICE}),flush=True)
        deadline = time.monotonic()+args.timeout
        try:
            while len(reports)<len(sequence) and time.monotonic()<deadline:
                if args.stop_file and args.stop_file.exists(): break
                server.handle_request()
                if current.get("capture") and time.monotonic()>current.get("deadline",deadline):
                    finish_audio()
        finally:
            orphan()
    return len(reports)==len(sequence) and all(x["passed"] for x in reports)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind",required=True)
    p.add_argument("--port",type=int,default=8443)
    p.add_argument("--directory",type=Path,required=True)
    p.add_argument("--modes",default="clean,pilot,pilot")
    p.add_argument("--microphone",help="opt in to bounded RAM-only acoustic analysis using a microphone name")
    p.add_argument("--output",type=Path)
    p.add_argument("--stop-file",type=Path)
    p.add_argument("--timeout",type=int,default=1200)
    sys.exit(0 if serve(p.parse_args()) else 1)
