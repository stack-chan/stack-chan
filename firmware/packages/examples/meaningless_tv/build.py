#!/usr/bin/env python3
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import re
import sys

parser=argparse.ArgumentParser()
parser.add_argument("--compiler",required=True)
parser.add_argument("--out",type=Path,required=True)
parser.add_argument("--origin",default="https://example.invalid")
parser.add_argument("--local-fixture",action="store_true")
parser.add_argument("--legacy-2d",action="store_true",help="Keep the original 2D programs for regression tests.")
parser.add_argument("--retained-example",action="store_true",help="Use the delegated V2 sample on channel 1.")
args=parser.parse_args()
if args.retained_example and (args.legacy_2d or not args.local_fixture):
    parser.error("The retained sample is a separate PC fixture.")
if not (re.fullmatch(r"https://[A-Za-z0-9.-]+(?::[0-9]{1,5})?",args.origin) or args.local_fixture and args.origin=="http://127.0.0.1:18765"):
    parser.error("Use an approved fixed HTTPS origin or the exact local fixture.")
fw=Path(__file__).resolve().parents[3]
here=Path(__file__).resolve().parent
out=args.out.resolve()
out.mkdir(parents=True,exist_ok=True)
sys.dont_write_bytecode=True
sys.path.insert(0,str(fw/"ports/esp_idf/tools"))
from child_wasm import normalize
from mod import package
def build(source, target, *flags, memory=524288):
    subprocess.run([args.compiler,"--target=wasm32","-mcpu=mvp","-std=c++20","-Oz","-nostdlib","-ffreestanding","-fno-builtin","-fno-exceptions","-fno-rtti",
        "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event","-Wl,--export-memory,--strip-all",f"-Wl,--max-memory={memory}",
        *["-I"+str(fw/p) for p in ["core/include","abi/include","sdk/core/include","sdk/providers/include"]],
        "-I"+str(out),*flags,str(fw/"sdk/src/memory.cpp"),str(fw/"core/conversation/turn.cpp"),str(source),"-o",str(target)],check=True)
names = ["pudding","elevator","chair"]
if any(len((args.origin + "/" + name + ".wasm").encode()) >= 256 for name in names):
    parser.error("Complete channel URLs must fit in 255 bytes.")
rows=[]
for i,name in enumerate(names):
    target=out/(name+".wasm")
    retained=args.retained_example and i==1
    source=here.parent/"retained_scene/child.cpp" if retained else here/("program.cpp" if args.legacy_2d else "scene_program.cpp")
    flags=["-DTEST_MODE=11"] if retained else []
    build(source,target,f"-DTV_CHANNEL={i}",*flags,memory=131072)
    data=normalize(target.read_bytes())
    target.write_bytes(data)
    assert 0<len(data)<=65536
    rows.append(dict(path="/"+target.name,length=len(data),sha256=hashlib.sha256(data).hexdigest(),permission=4 if retained else 1 if args.legacy_2d else 2))
json_path=out/"catalog.json"
json_path.write_text(json.dumps(rows,indent=2)+"\n")
line=lambda r:'{"%s",%d,{%s},%d}'%(r["path"],r["length"],",".join("0x"+r["sha256"][i:i+2] for i in range(0,64,2)),r["permission"])
(out/"catalog.generated.hpp").write_text('struct Entry { const char* path; unsigned length; unsigned char hash[32]; unsigned permission; };\nconstexpr Entry catalog[]{'+',\n'.join(map(line,rows))+'};\nconstexpr unsigned catalogCount=sizeof(catalog)/sizeof(*catalog);\n')
build(here/"player.cpp",out/"player.wasm",'-DTV_ORIGIN="'+args.origin+'"')
(out/"player.scmod").write_bytes(package((out/"player.wasm").read_bytes(),0))
print(json_path.read_text())
