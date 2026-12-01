"""Serve paced, CA-verified HTTPS speech and validate the guest's binary report."""
import argparse
from array import array
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import math
from pathlib import Path
import ssl
import struct
import sys
import time
import wave
import zlib

FORMAT = struct.Struct("<IIIIQQQQIIIIIIIi")
NAMES = ("bytes", "crc32", "command", "frames", "elapsed_us", "first_frame_us", "last_frame_us",
         "max_frame_gap_us", "submitted_frames", "output_frames", "output_rate", "underruns",
         "longest_underrun_us", "output_level_q15", "peak_level_q15", "status")


def speech(path):
    with wave.open(str(path)) as wav:
        if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (1, 2, 16000):
            raise ValueError("use a 16 kHz mono signed 16-bit WAV")
        samples = array("h")
        samples.frombytes(wav.readframes(wav.getnframes()))
    if sys.byteorder != "little":
        samples.byteswap()
    # Cut quiet edges, then fit the entire utterance within three seconds.
    voiced = [i for i, x in enumerate(samples) if abs(x) >= 256]
    if not voiced:
        raise ValueError("speech fixture is silent")
    source = samples[max(0, voiced[0]-160):voiced[-1]+161]
    count = min(44800, len(source))
    body = array("h", (source[i*len(source)//count] for i in range(count)))
    result = array("h", [0])*800 + body + array("h", [0])*(48000-count-800)
    if sys.byteorder != "little":
        result.byteswap()
    return result.tobytes()


def summarize(report, pcm):
    return summarize_counts(report, len(pcm), zlib.crc32(pcm))


def summarize_counts(report, length, crc):
    d = dict(zip(NAMES, FORMAT.unpack(report)))
    d["fps"] = round(d["frames"] * 1e6 / d["elapsed_us"], 2) if d["elapsed_us"] else None
    presentation_span = d["last_frame_us"] - d["first_frame_us"]
    d["presentation_fps"] = (round((d["frames"] - 1) * 1e6 / presentation_span, 2)
                             if presentation_span > 0 and d["frames"] >= 2 else None)
    d["expected_output_ms"] = length / 32
    d["output_clock_ms"] = (round(1000*d["output_frames"]/d["output_rate"], 3) if d["output_rate"] else None)
    d["extra_window_ms"] = round(d["elapsed_us"]/1000 - d["expected_output_ms"], 3)
    d["passed"] = (d["status"] == 0 and d["bytes"] == length and d["crc32"] == crc
                   and d["elapsed_us"] > 0 and d["frames"] > 1 and d["max_frame_gap_us"] > 0
                   and d["submitted_frames"] * 2 == length and d["output_frames"] > 0
                   and d["output_clock_ms"] is not None
                   and abs(d["output_clock_ms"] - d["expected_output_ms"]) <= 300
                   and d["peak_level_q15"] > 0 and d["underruns"] == 0)
    return d


def mix_pilot(pcm, offset_samples=0):
    from acoustic import PILOT_HZ
    samples = array("h")
    samples.frombytes(pcm)
    if sys.byteorder != "little":
        samples.byteswap()
    for i, sample in enumerate(samples):
        tone = round(3276.7 * math.sin(2*math.pi*PILOT_HZ*(offset_samples+i)/16000))
        samples[i] = min(32767, max(-32768, sample+tone))
    if sys.byteorder != "little":
        samples.byteswap()
    return samples.tobytes()


def serve(args):
    reference = speech(args.wav)
    pcm = mix_pilot(reference) if args.pilot else reference
    state = {"reports": [], "mic": None, "last_get": None, "acoustic": None}
    def finish_capture():
        mic, state["mic"] = state["mic"], None
        if mic is not None:
            try:
                return mic.finish(reference, args.pilot)
            except Exception as err:
                return {"error": str(err)}
    def save_acoustic_only():
        acoustic = finish_capture()
        if acoustic is None:
            return
        state["acoustic"] = acoustic
        record = {"kind": "acoustic_only", "fetch": state["last_get"], "acoustic": acoustic}
        print(json.dumps(record), flush=True)
        if args.output:
            path = args.output.with_suffix(".acoustic.jsonl")
            with path.open("a", encoding="utf-8") as f:
                f.write(json.dumps(record)+"\n")
    class Handler(BaseHTTPRequestHandler):
        def reply(self, code, body=b"", mime="application/octet-stream"):
            self.send_response(code)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if body:
                self.wfile.write(body)
        def do_GET(self):
            if self.path == "/health":
                return self.reply(200, b"ready")
            if self.path != "/pcm":
                return self.reply(404)
            save_acoustic_only()
            state["acoustic"] = None
            state["mic_error"] = None
            if args.microphone is not None:
                try:
                    from acoustic import Capture
                    state["mic"] = Capture(args.microphone)
                    if args.pilot:
                        time.sleep(.16)
                except Exception as err:
                    state["mic_error"] = str(err)
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(pcm)))
            self.end_headers()
            start = time.monotonic()
            state["capture_expiry"] = start + 7
            state["last_get"] = {"peer": self.client_address[0], "tls": self.connection.version(),
                                 "prefill_bytes": 8000, "write_bytes": args.write_bytes,
                                 "pilot": args.pilot,
                                 "interval_ms": args.write_bytes/32, "bytes_per_second": 32000}
            self.wfile.write(pcm[:8000])
            for pos in range(8000, len(pcm), args.write_bytes):
                end = min(pos + args.write_bytes, len(pcm))
                due = start + (end-8000)/32000
                time.sleep(max(0, due-time.monotonic()))
                self.wfile.write(pcm[pos:end])
            state["last_get"]["send_ms"] = round(1000*(time.monotonic()-start), 2)
        def do_POST(self):
            if self.path != "/report" or int(self.headers.get("Content-Length", 0)) != FORMAT.size:
                return self.reply(422)
            self.connection.settimeout(10)
            report = self.rfile.read(FORMAT.size)
            if len(report) != FORMAT.size or state["last_get"] is None:
                return self.reply(422)
            data = summarize(report, pcm)
            data["fetch"] = state["last_get"]
            state["last_get"] = None
            if args.pilot and state["mic"] is not None:
                time.sleep(.16)
            data["acoustic"] = finish_capture() or state["acoustic"]
            if state.get("mic_error"):
                data["acoustic"] = {"error": state["mic_error"]}
            data["trial"] = len(state["reports"])+1
            state["reports"].append(data)
            print(json.dumps(data), flush=True)
            if args.output:
                with args.output.open("a", encoding="utf-8") as f:
                    f.write(json.dumps(data)+"\n")
            return self.reply(204 if len(state["reports"]) >= args.trials else 202)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(args.directory/"server.pem", args.directory/"server-key.pem")
    with HTTPServer((args.bind, args.port), Handler) as server:
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
        server.timeout = 1
        print(json.dumps({"listening": f"https://{args.bind}:{args.port}", "pcm_bytes": len(pcm),
                          "crc32": zlib.crc32(pcm), "trials": args.trials,
                          "microphone": args.microphone}), flush=True)
        until = time.monotonic() + args.timeout
        try:
            while len(state["reports"]) < args.trials and time.monotonic() < until:
                if args.stop_file and args.stop_file.exists():
                    break
                server.handle_request()
                if state["mic"] is not None and time.monotonic() >= state.get("capture_expiry", until):
                    save_acoustic_only()
        finally:
            save_acoustic_only()
    return len(state["reports"]) == args.trials and all(d["passed"] for d in state["reports"])


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind", required=True)
    p.add_argument("--port", type=int, default=8443)
    p.add_argument("--directory", type=Path, required=True)
    p.add_argument("--wav", type=Path, required=True)
    p.add_argument("--trials", type=int, default=3)
    p.add_argument("--timeout", type=int, default=1200)
    p.add_argument("--write-bytes", type=int, choices=(640, 3200), default=640,
                   help="bytes per TLS write after the initial 8000-byte prefill, at 32000 B/s")
    p.add_argument("--output", type=Path)
    p.add_argument("--microphone", help="opt in to a seven-second RAM-only capture; use a device name substring such as Realtek")
    p.add_argument("--pilot", action="store_true", help="mix a continuous 2800 Hz signal at -20 dBFS into speech")
    p.add_argument("--stop-file", type=Path,
                   help="stop when this local file exists, saving RAM-only audio comparison metrics for an unfinished trial")
    sys.exit(0 if serve(p.parse_args()) else 1)
