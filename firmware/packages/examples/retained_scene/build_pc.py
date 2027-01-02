from pathlib import Path
import os,shutil,subprocess,shlex,sys
win=Path(__file__).resolve().parents[4]
stage=Path.home()/"scene3d-v2-pc"
base=stage/"src"; out=stage/"out"
src=win/"firmware"; fw=base/"firmware"
cached=Path(os.environ["SC_TV_CACHE"])/"native-build/build"
# Only the source needed for this PC fixture; external SDK/ShapoGFX/Wasm3 are never copied.
for rel in ("abi/include","core/include","sdk/core/include","sdk/providers/include","ports/esp_idf/components/expression","ports/esp_idf/main","runtime","ports/esp_idf/components/mod_loader","core/mod","core/conversation","packages/examples/retained_scene","packages/examples/meaningless_tv","sdk/src"):
    a=src/rel;b=fw/rel
    for p in a.rglob("*"):
        if p.is_file() and p.suffix in (".h",".hpp",".cpp",".inc"):
            target=b/p.relative_to(a);target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(p,target)
out.mkdir(parents=True,exist_ok=True)
flags=(cached/"CMakeFiles/tv_fixture.dir/flags.make").read_text()
# The cache may have been prepared in a different checkout.
suffix="/firmware/ports/esp_idf/components/mod_loader/include"
includes=next(l for l in flags.splitlines() if l.startswith("CXX_INCLUDES = "))
old=next(x[2:-len(suffix)] for x in shlex.split(includes) if x.startswith("-I") and x.endswith(suffix))
def line(key):return shlex.split(next(l for l in flags.splitlines() if l.startswith(key+" = ")).split(" = ",1)[1].replace(old,str(base)))
cflags=line("CXX_FLAGS")+line("CXX_DEFINES")+line("CXX_INCLUDES")
def run(cmd,**kw):
 print("+",shlex.join(map(str,cmd)),flush=True)
 subprocess.run(cmd,check=True,**kw)
def compile_obj(rel,name):
 tgt=out/name
 if focus and name!="fixture.o":return tgt
 flags=["-DSTACKCHAN_SCENE3D_FIXTURE"] if name=="canvas.o" else []
 run(["c++",*cflags,*flags,"-c",str(fw/rel),"-o",str(tgt)],timeout=20);return tgt
host_paths=["abi/include","core","core/include","vendor/stackchan-voice/include","ports/esp_idf/main"]
host_paths += ["ports/esp_idf/components/"+component+"/include" for component in ("mod_host","mod_loader","voice","expression","robot_io","speech")]
if not os.environ.get("SC_FACE_ONLY"):run(["c++","-std=c++20","-fsyntax-only",*["-I"+str(src/p) for p in host_paths],
     str(src/"runtime/installed_mod.cpp")],timeout=20)
# Normal guest, standard package() implementation below.
clang=shutil.which("clang++")
assert clang
# Compile the installed public include first and instantiate the documented child call.
example=(src/"ports/esp_idf/docs/mod/scene3d_ja.md").read_text().split("## 動的な子Wasm")[1].split("```cpp")[1].split("```")[0]
run([clang,"--target=wasm32","-std=c++20","-ffreestanding","-fsyntax-only","-x","c++",
     *["-I"+str(fw/p) for p in ("core/include","abi/include","sdk/core/include","sdk/providers/include")],"-"],
    input=("#include <stackchan/scene3d_v2.hpp>\n"+example+
           "\ntemplate stackchan::Status startChannel<64>(stackchan::MainScreenHandle, stackchan::ChildArtifact<64>&, uint32_t, const uint8_t (&)[32]);").encode())
g=fw/"packages/examples/retained_scene/mod.cpp"
guest_flags=[clang,"--target=wasm32","-mcpu=mvp","-std=c++20","-Oz","-nostdlib","-ffreestanding","-fno-builtin","-fno-exceptions","-fno-rtti",
 "-Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event","-Wl,--export-memory,--strip-all","-Wl,--max-memory=524288",
 *["-I"+str(fw/p) for p in ("core/include","abi/include","sdk/core/include","sdk/providers/include")],
 str(fw/"sdk/src/memory.cpp"),str(fw/"core/conversation/turn.cpp"),]
run([*guest_flags,str(g),"-o",str(out/"retained.wasm")],timeout=10)
sys.dont_write_bytecode=True
sys.path.insert(0,str(src/"ports/esp_idf/tools"))
from mod import package,unpack
import hashlib
archive=out/"standard-face.scmod"
run(["python3",str(src/"ports/esp_idf/tools/mod.py"),"build",str(src/"packages/standard_face/mod.cpp"),
     "--speed","--compiler",clang,"-o",str(archive)],timeout=15)
wasm,generation=unpack(archive.read_bytes())
assert generation==0
from face_slots import provision
provision(archive.read_bytes(),out)
print("standard-face SHA256",hashlib.sha256(archive.read_bytes()).hexdigest(),"wasm",hashlib.sha256(wasm).hexdigest(),flush=True)
from child_wasm import normalize
focus=os.environ.get("SC_FACE_ONLY")
if focus=="1":
    # Guest-only iteration against a previously built native oracle.
    sys.exit(0)
child_flags=[flag.replace("max-memory=524288","max-memory=131072") for flag in guest_flags]
for i in range(0 if focus else 19):
    source=g.with_name("child.cpp") if i<18 else src/"packages/examples/meaningless_tv/mixed_program.cpp"
    target=out/(f"child{i}.wasm" if i<18 else "mixed.wasm")
    run([*child_flags,f"-DTEST_MODE={i}",str(source),"-o",str(target)],timeout=10)
    target.write_bytes(normalize(target.read_bytes()))
(out/"retained.scmod").write_bytes(package((out/"retained.wasm").read_bytes(),1))
items={
 "mod_loader.cpp.o":compile_obj("ports/esp_idf/components/mod_loader/mod_loader.cpp","loader.o"),
 "drawer_model.cpp.o":compile_obj("ports/esp_idf/components/expression/drawer_model.cpp","drawer.o"),
 "mini_canvas.cpp.o":compile_obj("ports/esp_idf/components/expression/mini_canvas.cpp","canvas.o"),
 "stackchan_widgets.cpp.o":compile_obj("ports/esp_idf/main/stackchan_widgets.cpp","widgets.o"),
 "fixture.cpp.o":compile_obj("packages/examples/retained_scene/fixture.cpp","fixture.o"),
}
extra=[compile_obj("ports/esp_idf/main/avatar3d.cpp","avatar.o"),compile_obj("runtime/mod_slots.cpp","slots.o"),compile_obj("core/mod/package.cpp","package.o")]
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
if focus:sys.exit(0)
# Link the TV and catalog fixtures against the production renderer without
# the interruption points used by the dedicated face regression.
args[args.index(str(out/"canvas.o"))]=str(compile_obj("ports/esp_idf/components/expression/mini_canvas.cpp","production_canvas.o"))
tv=out/"tv"
run(["python3",str(src/"packages/examples/meaningless_tv/build.py"),"--compiler",clang,"--out",str(tv),
     "--origin","http://127.0.0.1:18765","--local-fixture","--retained-example"],timeout=15)
tv_obj=compile_obj("packages/examples/meaningless_tv/fixture.cpp","tv.o")
args[args.index(str(out/"fixture.o"))]=str(tv_obj)
args[args.index(str(out/"fixture"))]=str(out/"tv_fixture")
run([command[0],*args],cwd=cached,timeout=10)
if "SC_V1_REFERENCE" in os.environ:
    reference=Path(os.environ["SC_V1_REFERENCE"])
    obj=compile_obj(reference/"scene_fixture.cpp","catalog.o")
    args[args.index(str(tv_obj))]=str(obj)
    args[args.index(str(out/"tv_fixture"))]=str(out/"catalog_fixture")
    run([command[0],*args],cwd=cached,timeout=10)
