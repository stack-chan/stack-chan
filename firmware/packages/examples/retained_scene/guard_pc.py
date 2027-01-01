from pathlib import Path
import fcntl,os,subprocess,signal,time,re,sys
src=Path("/mnt/c/Users/sskw/codex-work/scene3d-v2-product-20270101/firmware/packages/examples/retained_scene")
win="/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"
def resources():
 vals=[int(x.strip()) for x in subprocess.check_output([win,"-NoProfile","-Command","(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory; (Get-PSDrive C).Free"],text=True,timeout=30).splitlines() if x.strip().isdigit()]
 assert len(vals)==2
 return vals[0]/1024,vals[1]/1024**3,int(re.search(r"MemAvailable:\s+(\d+)",Path("/proc/meminfo").read_text())[1])/1024
def others(sid):
 ret=[]
 for l in subprocess.check_output(["ps","-eo","pid,sid,comm"],text=True).splitlines()[1:]:
  pid,s,c=l.split(None,2)
  if int(s)!=sid and re.fullmatch(r"(.{0,8}(gcc|g\+\+)|cc1plus|cc1|ninja|clang.*|xtensa.*|riscv.*gcc)",c):ret.append(l)
 return ret
with open("/home/sskw/.local/share/stackchan-build/local-esp32-build.lock","a") as lock:
 fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
 ram,disk,guest=resources()
 print(f"Win={ram:.0f}MiB C={disk:.2f}GiB guest={guest:.0f}MiB compilers={others(-1)}",flush=True)
 if ram<6144 or disk<16 or guest<6144 or others(-1):raise SystemExit(20)
 started=time.monotonic()
 out=Path("/home/sskw/scene3d-v2-pc");out.mkdir(exist_ok=True)
 avatar=sys.argv[1:]==["--avatar"]
 script=src.parents[2]/"ports/esp_idf/tests/avatar3d.py" if avatar else src/"build_pc.py"
 if avatar:
  os.environ.setdefault("STACKCHAN_SHAPOGFX_SOURCE","/home/sskw/host61-pr/firmware/ports/esp_idf/.shapo-gfx")
 logfile=out/("avatar.log" if avatar else "build.log")
 with logfile.open("w") as log:
  proc=subprocess.Popen(["python3",str(script)],stdout=log,stderr=subprocess.STDOUT,start_new_session=True)
  try:
   while proc.poll() is None:
    time.sleep(1);ram,disk,guest=resources()
    print(f"elapsed={time.monotonic()-started:.1f}s Win={ram:.0f} C={disk:.2f} guest={guest:.0f}",flush=True)
    if ram<4096 or disk<10 or guest<2048 or others(proc.pid) or time.monotonic()-started>45:raise RuntimeError("resource/time gate")
  except BaseException:
   os.killpg(proc.pid,signal.SIGTERM);proc.wait();raise
 print("compile rc",proc.returncode,"elapsed",time.monotonic()-started,flush=True)
 if avatar:
  print(logfile.read_text()[-1500:])
  raise SystemExit(proc.returncode)
 if proc.returncode:raise SystemExit(proc.returncode)
 proc=subprocess.run([str(out/"out/fixture"),str(out/"out/retained.scmod")],cwd=out/"out",text=True,capture_output=True,timeout=10)
 (out/"run.log").write_text(proc.stdout+proc.stderr);print(proc.stdout+proc.stderr,flush=True)
 if proc.returncode:raise SystemExit(proc.returncode)
 if os.environ.get("SC_FACE_ONLY"):raise SystemExit(0)
 if "SC_V1_REFERENCE" in os.environ:
  import hashlib,json,tempfile
  reference=Path(os.environ["SC_V1_REFERENCE"])/"final-candidate"
  manifest=json.loads((reference/"compiled-manifest.json").read_text())
  assert manifest["all_complete"] and len(manifest["programs"])==100
  with tempfile.TemporaryDirectory(dir=out) as tmp:
   temp=Path(tmp)
   for index,row in enumerate(manifest["programs"],1):
    name=f"{index:03}.wasm"
    data=(reference/"out"/name).read_bytes()
    assert hashlib.sha256(data).hexdigest()==row["sha256"]
    (temp/name).write_bytes(data)
   with (out/"catalog.log").open("w") as log:
    subprocess.run([str(out/"out/catalog_fixture"),tmp,"0","100"],check=True,timeout=20,stdout=log)
   assert len(list(temp.glob("*.ppm")))==400
   for image in temp.glob("*.ppm"):
    assert image.read_bytes()==(reference/"out"/image.name).read_bytes(),image.name
   print("V1 reference: 100 verified Wasm, 6500 events, 400 identical PPM images",flush=True)
 from http.server import HTTPServer, SimpleHTTPRequestHandler
 from functools import partial
 from threading import Thread
 def run_tv(tv,name,*args):
  handler=partial(SimpleHTTPRequestHandler,directory=str(tv))
  with HTTPServer(("127.0.0.1",18765),handler) as server:
   thread=Thread(target=server.serve_forever,daemon=True)
   thread.start()
   try:
    proc=subprocess.run([str(out/"out/tv_fixture"),str(tv),*args],cwd=tv,text=True,capture_output=True,timeout=20)
    (out/(name+".log")).write_text(proc.stdout+proc.stderr)
    print(name,proc.stdout+proc.stderr,flush=True)
    if proc.returncode:raise SystemExit(proc.returncode)
   finally:
    server.shutdown()
    thread.join()
 run_tv(out/"out/tv","tv","--retained")
 if "SC_V1_REFERENCE" in os.environ:
  import shutil
  cache=Path("/tmp/meaningless-tv-3d-20270101")
  for name,folder,args in [("v1",cache,[]),("legacy",cache/"legacy",["--legacy"])]:
   with tempfile.TemporaryDirectory(dir=out) as tmp:
    for wasm in folder.glob("*.wasm"):
     shutil.copyfile(wasm,Path(tmp)/wasm.name)
    run_tv(Path(tmp),name,*args)
