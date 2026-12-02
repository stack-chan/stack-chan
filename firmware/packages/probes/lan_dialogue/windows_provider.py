"""Local HTTPS gateway for Japanese Whisper, LM Studio chat, and Windows Haruka."""
import argparse
import hashlib
import io
import json
import ssl
import struct
import subprocess
import sys
import threading
import time
import urllib.request
import uuid
import wave
import zlib
from array import array
from contextlib import closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

from stimulus_window import IgnoredCapture

PACKAGES = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PACKAGES / "live_tts"))
from server import mix_pilot, sentences, synthesize

PCM_LIMIT = 30 * 32000
SYSTEM = ("あなたは小さなロボット、スタックチャンです。相手の発言と会話の流れを踏まえ、"
          "自然な日本語の一、二文、合わせて六十字以内を目安に返事をします。"
          "声に出して会話するので、箇条書きや絵文字は使いません。")


def post_local(url, data, content_type):
    request = urllib.request.Request(url, data=data, headers={"Content-Type": content_type})
    with urllib.request.urlopen(request, timeout=45) as response:
        return json.load(response)


class ReazonSpeech:
    def __init__(self, directory):
        import sherpa_onnx
        self.engine = sherpa_onnx.OfflineRecognizer.from_transducer(
            encoder=str(directory/"encoder-epoch-99-avg-1.int8.onnx"),
            decoder=str(directory/"decoder-epoch-99-avg-1.onnx"),
            joiner=str(directory/"joiner-epoch-99-avg-1.int8.onnx"),
            tokens=str(directory/"tokens.txt"),num_threads=3,decoding_method="modified_beam_search")
        self.lock = threading.Lock()

    def recognize(self, pcm):
        import numpy as np
        samples = np.frombuffer(pcm,dtype="<i2").astype(np.float32) / 32768
        with self.lock:
            stream = self.engine.create_stream()
            stream.accept_waveform(16000,np.pad(samples,(4000,8000)))
            self.engine.decode_stream(stream)
            return stream.result.text.strip()


def transcribe(pcm, url, recognizer=None):
    if len(pcm) < 3200 or len(pcm) % 2:
        raise ValueError("expected at least 100 ms of signed mono PCM")
    samples = array("h", pcm)
    peak = max(map(abs, samples))
    rms = (sum(x*x for x in samples) / len(samples)) ** 0.5
    if peak < 40 or rms < 5:
        raise ValueError("no audible input")
    gain = min(16, 24000 / peak)
    if gain > 1:
        pcm = array("h", (round(x*gain) for x in samples)).tobytes()
    metrics = {"audio_ms":len(pcm)/32,"peak":peak,"rms":round(rms,1)}
    if recognizer:
        text = recognizer.recognize(pcm)
        if not text:
            raise ValueError("recognizer found no speech")
        return text, metrics
    wav = io.BytesIO()
    with wave.open(wav, "wb") as stream:
        stream.setparams((1, 2, 16000, 0, "NONE", "not compressed"))
        stream.writeframes(pcm)
    boundary = uuid.uuid4().hex
    fields = {"language":"ja", "response_format":"json", "temperature":"0.0"}
    body = bytearray()
    for key, value in fields.items():
        body.extend(f'--{boundary}\r\nContent-Disposition: form-data; name="{key}"\r\n\r\n{value}\r\n'.encode())
    body.extend(f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="speech.wav"\r\nContent-Type: audio/wav\r\n\r\n'.encode())
    body.extend(wav.getvalue())
    body.extend(f"\r\n--{boundary}--\r\n".encode())
    text = post_local(url, bytes(body), f"multipart/form-data; boundary={boundary}")["text"].strip()
    if not text:
        raise ValueError("recognizer found no speech")
    return text, metrics


def unpack_messages(body):
    messages = []
    pos = 0
    while pos+8 <= len(body):
        role, n = struct.unpack_from("<II",body,pos)
        pos += 8
        if role > 1 or pos+n > len(body):
            raise ValueError("invalid message record")
        messages.append({"role":("user","assistant")[role],"content":body[pos:pos+n].decode()})
        pos += n
    if pos != len(body):
        raise ValueError("partial message record")
    return messages


def respond(messages, args):
    if not isinstance(messages, list) or not messages or messages[-1].get("role") != "user":
        raise ValueError("expected conversation ending with user")
    history = [{"role":"system", "content":SYSTEM}]
    for entry in messages[-9:]:
        role, text = entry["role"], entry["content"]
        if role not in ("user", "assistant") or not isinstance(text, str) or not text.strip():
            raise ValueError("invalid dialogue message")
        history.append({"role":role, "content":text})
    data = {"model":args.model, "messages":history, "max_tokens":110, "temperature":0.4}
    result = post_local(args.llm, json.dumps(data).encode(), "application/json")
    answer = result["choices"][0]["message"]["content"].strip()
    if not answer:
        raise RuntimeError("empty model response")
    return answer, {"history_messages":len(history)-1, "tokens":result.get("usage",{}).get("completion_tokens")}


class State:
    def __init__(self, args):
        self.args = args
        self.lock = threading.Lock()
        self.parts = {}
        from render_fixture import Fixture

        self.fixture = Fixture(args.render_fixture) if args.render_fixture else None
        self.turn = 0
        self.stt_turn = 0
        self.recognizer = ReazonSpeech(args.reazonspeech) if args.reazonspeech else None
        from stimulus_window import CaptureGate

        self.gate = (
            CaptureGate(self.fixture, args.evidence_dir, self.recognizer) if self.fixture else None
        )
        self.model_lock = threading.Lock()
        self.model_api = urlsplit(args.llm)._replace(path="/api/v1/models",query="",fragment="").geturl()
        if args.evidence_dir:
            args.evidence_dir.mkdir(parents=True, exist_ok=True)

    def model_loaded(self):
        with urllib.request.urlopen(self.model_api,timeout=3) as response:
            models = json.load(response)["models"]
        return any(instance["id"] == self.args.model for model in models
                   if model["key"] == self.args.model for instance in model["loaded_instances"])

    def ensure_model(self):
        with self.model_lock:
            if self.model_loaded():
                return
            if self.args.lmstudio_cpu:
                subprocess.run([self.args.lmstudio_cpu,"load",self.args.model,"--gpu","off",
                                "--context-length","3072","--parallel","1","-y"],check=True,
                               timeout=45,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            else:
                config = {"model":self.args.model,"context_length":3072,"parallel":1}
                post_local(self.model_api+"/load",json.dumps(config).encode(),"application/json")
            if not self.model_loaded():
                raise RuntimeError("LM Studio model could not be loaded")
            self.emit("model_loaded",model=self.args.model)

    def expire(self):
        with self.lock:
            for peer, (deadline, _) in list(self.parts.items()):
                if deadline < time.monotonic():
                    del self.parts[peer]

    def fragment(self, path, peer, body):
        with self.lock:
            if path == "/transcribe-reset":
                self.parts[peer] = (time.monotonic()+30, bytearray())
                return None
            if path == "/transcribe-part" and peer not in self.parts:
                raise ValueError("reset required before a fragment")
            _, pcm = self.parts.pop(peer, (0, bytearray()))
            if len(body) % 2 or len(pcm)+len(body) > PCM_LIMIT:
                raise ValueError("invalid or oversized PCM")
            pcm.extend(body)
            if path == "/transcribe-part":
                self.parts[peer] = (time.monotonic()+30, pcm)
                return None
            return bytes(pcm)

    def emit(self, kind, **data):
        record = {"kind":kind, "epoch_ms":time.time_ns()//1000000, **data}
        display = record if self.args.show_text or self.args.evidence_dir else {
            key:value for key,value in record.items() if key != "text"}
        print(json.dumps(display, ensure_ascii=True), flush=True)
        if self.args.evidence_dir:
            with self.lock, (self.args.evidence_dir/"events.jsonl").open("a",encoding="utf8") as out:
                out.write(json.dumps(record, ensure_ascii=False)+"\n")


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 20

    def reply(self, code, text=""):
        body = text.encode("utf8")
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection","close")
        self.end_headers()
        self.close_connection = True
        self.wfile.write(body)

    def do_GET(self):
        if self.path != "/health":
            return self.reply(404)
        state = self.server.state
        if state.args.keep_model_loaded:
            try:
                if not state.model_loaded():
                    return self.reply(503,"language model unavailable")
            except (OSError,KeyError,ValueError):
                return self.reply(503,"language model unavailable")
        self.reply(200,"ready")

    def do_POST(self):
        state = self.server.state
        args = state.args
        peer = self.client_address[0]
        start = time.monotonic()
        self.streaming = False
        self.connection.settimeout(20)
        if args.peer and peer not in (args.peer,"127.0.0.1"):
            return self.reply(403)
        try:
            length = int(self.headers.get("Content-Length",-1))
            limit = {"/transcribe":PCM_LIMIT,"/transcribe-reset":0,"/transcribe-part":65536,
                     "/synthesize":4096,"/respond":18000,"/dialogue-report":16000}.get(self.path)
            if limit is None:
                return self.reply(404)
            if not 0 <= length <= limit:
                return self.reply(413)
            body = self.rfile.read(length)
            if len(body) != length:
                return self.reply(400)
            if self.path.startswith("/transcribe"):
                pcm = state.fragment(self.path, peer, body)
                if pcm is None:
                    return self.reply(204)
                if args.evidence_dir:
                    with state.lock:
                        state.stt_turn += 1
                        stt_turn = state.stt_turn
                    stimulus = args.evidence_dir / f"stimulus-{stt_turn}.pcm"
                    if stimulus.exists():
                        try:
                            from input_alignment import compare
                            state.emit("input_alignment", turn=stt_turn, **compare(stimulus.read_bytes(),pcm))
                        except (ImportError,ValueError) as problem:
                            state.emit("input_alignment_unavailable",turn=stt_turn,reason=str(problem))
                text, metrics = (
                    state.gate.recognize(peer, pcm)
                    if state.gate
                    else transcribe(pcm, args.stt, state.recognizer)
                )
                state.emit("transcribed", peer=peer, text=text, elapsed_ms=round(1000*(time.monotonic()-start)), **metrics)
            elif self.path == "/respond":
                if args.keep_model_loaded:
                    state.ensure_model()
                messages = (unpack_messages(body) if self.headers.get_content_type()=="application/octet-stream"
                            else json.loads(body)["messages"])
                try:
                    text, metrics = (
                        state.fixture.respond(messages)
                        if state.fixture
                        else respond(messages, args)
                    )
                except urllib.error.HTTPError as error:
                    if (
                        not args.keep_model_loaded
                        or error.code not in (400, 404, 503)
                        or state.model_loaded()
                    ):
                        raise
                    state.ensure_model()
                    text, metrics = respond(messages, args)
                state.emit("responded", peer=peer, text=text, elapsed_ms=round(1000*(time.monotonic()-start)), **metrics)
            elif self.path == "/synthesize":
                return self.speak(body.decode(), start)
            else:
                if self.headers.get_content_type() == "application/octet-stream":
                    names = ("last_voiced_us vad_end_us stt_end_us llm_end_us tts_open_us first_output_us "
                             "reply_first_frame_us reply_last_frame_us reply_max_frame_gap_us window_us "
                             "turn ok captured_frames speech_blocks vad_peak submitted_frames output_frames "
                             "output_rate underruns longest_gap_us peak_level_q15 reply_frames window_frames pcm_bytes").split()
                    fmt = "<10Q14I"
                    if len(body) == 160:
                        names.extend("capture_span_us capture_max_gap_us capture_blocks capture_block_frames".split())
                        fmt += "QQII"
                    elif len(body) != 136:
                        raise ValueError("invalid report size")
                    report = dict(zip(names,struct.unpack(fmt,body)))
                    if report["first_output_us"] and report["last_voiced_us"]:
                        report["response_us"] = report["first_output_us"] - report["last_voiced_us"]
                else:
                    report = json.loads(body)
                state.emit(
                    "dialogue_report",
                    peer=peer,
                    report=report,
                    **(state.gate.tags(peer) if state.gate else {}),
                )
                return self.reply(204)
            return self.reply(200,text)
        except IgnoredCapture as error:
            state.emit("fixture_ignored", peer=peer, attempt=error.attempt, reason=str(error))
            self.reply(422)
        except (ValueError, KeyError, AttributeError, TypeError) as error:
            state.emit("invalid_request", path=self.path, reason=str(error))
            self.reply(422)
        except (OSError, RuntimeError, subprocess.SubprocessError) as error:
            state.emit("provider_error", path=self.path, reason=str(error))
            if not self.streaming:
                self.reply(503)

    def speak(self, text, start):
        state = self.server.state
        parts = sentences(text)
        if not parts:
            raise ValueError("no text")
        with state.lock:
            state.turn += 1
            turn = state.turn
        modes = state.args.modes.split(",")
        pilot = turn <= len(modes) and modes[turn-1] == "pilot"
        evidence = state.args.evidence_dir
        sent = 0
        first = None
        generated = 0
        crc = 0
        reference = bytearray() if evidence else None
        pending = bytearray()
        def send(chunk):
            nonlocal sent, first, crc
            if first is None:
                first = time.monotonic()
            else:
                time.sleep(max(0, first + max(0,sent+len(chunk)-8000)/32000 - time.monotonic()))
            self.wfile.write(f"{len(chunk):x}\r\n".encode()+chunk+b"\r\n")
            sent += len(chunk)
            crc = zlib.crc32(chunk,crc)

        source = state.fixture.waveforms(text) if state.fixture else synthesize(parts)
        with closing(source) as waveforms:
            for pcm,_ in waveforms:
                if not generated:
                    self.send_response(200)
                    self.send_header("Content-Type","application/octet-stream")
                    self.send_header("Transfer-Encoding","chunked")
                    self.send_header("Connection","close")
                    self.end_headers()
                    self.streaming = True
                    self.close_connection = True
                if reference is not None:
                    reference.extend(pcm)
                pending.extend(mix_pilot(pcm,generated//2) if pilot else pcm)
                generated += len(pcm)
                size = 3200 if sent else 8000
                while len(pending)>=size:
                    send(bytes(pending[:size]))
                    del pending[:size]
                    size = 3200
        if pending:
            send(pending)
        self.wfile.write(b"0\r\n\r\n")
        info = {"turn":turn, "text":text, "pilot":pilot, "pcm_bytes":sent, "duration_ms":sent/32,
                "first_pcm_ms":round(1000*(first-start)), "stream_ms":round(1000*(time.monotonic()-start)),
                "emitted_crc32":crc}
        if evidence:
            (evidence/f"reply-{turn}.pcm").write_bytes(reference)
            info["source_sha256"] = hashlib.sha256(reference).hexdigest()
            (evidence/f"reply-{turn}.json").write_text(json.dumps(info,ensure_ascii=False),encoding="utf8")
        state.emit(
            "tts_done", **info, **(state.gate.tags(self.client_address[0]) if state.gate else {})
        )


class Service(ThreadingHTTPServer):
    def service_actions(self):
        self.state.expire()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tls",type=Path,required=True)
    parser.add_argument("--bind",default="127.0.0.1")
    parser.add_argument("--port",type=int,default=8443)
    parser.add_argument("--peer",help="Optional allowed device address")
    parser.add_argument("--stt",default="http://127.0.0.1:8178/inference")
    parser.add_argument("--reazonspeech",type=Path,help="Use a local ReazonSpeech k2-v2 model directory instead of Whisper")
    parser.add_argument("--llm",default="http://127.0.0.1:1234/v1/chat/completions")
    parser.add_argument("--model",default="qwen3-4b-instruct-2507")
    parser.add_argument("--keep-model-loaded",action="store_true",help="Check LM Studio model residency and reload after eviction")
    parser.add_argument("--lmstudio-cpu",metavar="LMS_EXE",help="Use the local LM Studio CLI to load the model on CPU")
    parser.add_argument(
        "--render-fixture",
        type=Path,
        help="Replay prepared PC stimulus and response for renderer benchmarks",
    )
    parser.add_argument("--evidence-dir",type=Path)
    parser.add_argument("--show-text",action="store_true",help="Print transcripts and replies to the console")
    parser.add_argument("--modes",default="clean")
    args = parser.parse_args()
    if args.render_fixture and (
        args.keep_model_loaded or not args.evidence_dir or args.modes != "clean"
    ):
        parser.error("renderer fixtures require an evidence directory and clean PCM")
    if any(m not in ("clean","pilot") for m in args.modes.split(",")):
        parser.error("modes must be clean or pilot")
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.minimum_version = ssl.TLSVersion.TLSv1_2
    tls.load_cert_chain(args.tls/"server.pem",args.tls/"server-key.pem")
    with Service((args.bind,args.port),Handler) as service:
        service.state = State(args)
        service.socket = tls.wrap_socket(service.socket,server_side=True,do_handshake_on_connect=False)
        service.state.emit("listening",bind=args.bind,port=args.port,model=args.model,
                           stt="ReazonSpeech k2-v2" if args.reazonspeech else args.stt)
        if args.keep_model_loaded:
            service.state.ensure_model()
        service.serve_forever()


if __name__ == "__main__":
    main()
