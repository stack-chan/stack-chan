from pathlib import Path
import shutil,subprocess,shlex,sys,time
win=Path("/mnt/c/Users/sskw/codex-work/scene3d-v2-product-20270101")
stage=Path("/home/sskw/scene3d-v2-pc")
base=stage/"src"; out=stage/"out"
src=win/"firmware"; fw=base/"firmware"
cached=Path("/tmp/meaningless-tv-3d-20270101/native-build/build")
# Only the source needed for this PC fixture; external SDK/ShapoGFX/Wasm3 are never copied.
for rel in ("abi/include","core/include","sdk/core/include","sdk/providers/include","ports/esp_idf/components/expression","ports/esp_idf/main","runtime","ports/esp_idf/components/mod_loader/include","core/mod","core/conversation","packages/examples/retained_scene","sdk/src"):
    a=src/rel;b=fw/rel
    for p in a.rglob("*"):
        if p.is_file() and p.suffix in (".h",".hpp",".cpp",".inc"):
            target=b/p.relative_to(a);target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(p,target)
out.mkdir(parents=True,exist_ok=True)
flags=(cached/"CMakeFiles/tv_fixture.dir/flags.make").read_text()
old="/mnt/c/Users/sskw/codex-work/meaningless-tv-3d-20270101/src"
def line(key):return shlex.split(next(l for l in flags.splitlines() if l.startswith(key+" = ")).split(" = ",1)[1].replace(old,str(base)))
cflags=line("CXX_FLAGS")+line("CXX_DEFINES")+line("CXX_INCLUDES")
def run(cmd,**kw):
 print("+",shlex.join(map(str,cmd)),flush=True)
 subprocess.run(cmd,check=True,**kw)
def compile_obj(rel,name):
 tgt=out/name;run(["c++",*cflags,"-c",str(fw/rel),"-o",str(tgt)],timeout=20);return tgt
# Normal guest, standard package() implementation below.
clang=shutil.which("clang++")
assert clang
g=fw/"packages/examples/retained_scene/mod.cpp"
run([clang,"--target=wasm32","-mcpu=mvp","-std=c++20","-Oz","-nostdlib","-ffreestanding","-fno-builtin","-fno-exceptions","-fno-rtti",
 "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event","-Wl,--export-memory,--strip-all","-Wl,--max-memory=524288",
 *["-I"+str(fw/p) for p in ("core/include","abi/include","sdk/core/include","sdk/providers/include")],
 str(fw/"sdk/src/memory.cpp"),str(fw/"core/conversation/turn.cpp"),str(g),"-o",str(out/"retained.wasm")],timeout=10)
sys.dont_write_bytecode=True
sys.path.insert(0,str(src/"ports/esp_idf/tools"))
from mod import package
(out/"retained.scmod").write_bytes(package((out/"retained.wasm").read_bytes(),0))
items={
 "drawer_model.cpp.o":compile_obj("ports/esp_idf/components/expression/drawer_model.cpp","drawer.o"),
 "mini_canvas.cpp.o":compile_obj("ports/esp_idf/components/expression/mini_canvas.cpp","canvas.o"),
 "stackchan_widgets.cpp.o":compile_obj("ports/esp_idf/main/stackchan_widgets.cpp","widgets.o"),
 "fixture.cpp.o":compile_obj("packages/examples/retained_scene/fixture.cpp","fixture.o"),
}
extra=[compile_obj("runtime/mod_slots.cpp","slots.o"),compile_obj("core/mod/package.cpp","package.o")]
command=shlex.split((cached/"CMakeFiles/tv_fixture.dir/link.txt").read_text())
args=[]
for item in command[1:]:
 if item=="tv_fixture":args.append(str(out/"fixture"))
 elif item.endswith(".o"):
  file=Path(item)
  args.append(str(items.get(file.name,cached/file if not file.is_absolute() else file)))
 else:args.append(item)
# Existing ShapoGFX objects contain duplicate gfx2d/rig.cpp.o/gfx3d/rig.cpp.o, retained by path; only named product TUs replaced.
args=[*args[:-2],*[str(x) for x in extra],*args[-2:]]
run([command[0],*args],cwd=cached,timeout=10)