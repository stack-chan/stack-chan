#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
fw=$(realpath "$here/../../..")
out=$(realpath -m "${1:?output directory}")
cache=$(realpath "${2:?cached prepared stackchan root}")
ccwasm="${3:?wasm32 clang++ path}"
export STACKCHAN_SHAPOGFX_SOURCE="$cache/firmware/ports/esp_idf/.shapo-gfx"
m3="$cache/firmware/ports/esp_idf/.wasm3/source"
port="$fw/ports/esp_idf"
expr="$port/components/expression"
python3 "$here/build.py" --compiler "$ccwasm" --out "$out" --origin http://127.0.0.1:18765 --local-fixture
python3 "$here/build.py" --compiler "$ccwasm" --out "$out/legacy" --origin http://127.0.0.1:18765 --local-fixture --legacy-2d
cp "$out/legacy/pudding.wasm" "$out/legacy2d.wasm"
for i in {0..14}; do
  "$ccwasm" --target=wasm32 -mcpu=mvp -Oz -std=c++20 -nostdlib -ffreestanding -fno-builtin -fno-exceptions -fno-rtti \
    -Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event,--export-memory,--max-memory=131072,--strip-all \
    -I"$fw/core/include" -I"$fw/abi/include" -I"$fw/sdk/core/include" -I"$fw/sdk/providers/include" \
    "$fw/sdk/src/memory.cpp" "$fw/core/conversation/turn.cpp" "$here/bad_program.cpp" -DBAD="$i" -o "$out/bad$i.wasm"
  python3 "$port/tools/child_wasm.py" "$out/bad$i.wasm" "$out/bad$i.wasm"
done
"$ccwasm" --target=wasm32 -mcpu=mvp -Oz -std=c++20 -nostdlib -ffreestanding -fno-builtin -fno-exceptions -fno-rtti \
  -Wl,--no-entry,--export=stackchan_abi_version,--export=stackchan_event,--export-memory,--max-memory=131072,--strip-all \
  -I"$fw/core/include" -I"$fw/abi/include" -I"$fw/sdk/core/include" -I"$fw/sdk/providers/include" \
  "$fw/sdk/src/memory.cpp" "$fw/core/conversation/turn.cpp" "$here/mixed_program.cpp" -o "$out/mixed.wasm"
python3 "$port/tools/child_wasm.py" "$out/mixed.wasm" "$out/mixed.wasm"
tmp="$out/native-build"
mkdir -p "$tmp"
ulimit -c 0
pid=""
cleanup(){ if [[ $pid ]];then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true;fi; }
trap cleanup EXIT
cd "$tmp"
cc -O2 -Dd_m3UseDispatchLoop=1 -Dd_m3HasGasMetering=1 -Dd_m3MaxLinearMemoryPages=8 -Dd_m3MaxNativeStack=16384 -I"$m3" -c \
 "$m3"/m3_{bind,code,compile,core,deterministic,env,exec,function,info,module,parse,snapshot,validate,xxh64}.c
for name in balloon drawer_font task_indicator settings_font sprites; do
  printf '.global _binary_%s_bin_start\n_binary_%s_bin_start:\n.incbin "%s/%s.bin"\n' "$name" "$name" "$expr" "$name"
done > assets.s
echo '.section .note.GNU-stack,"",@progbits' >> assets.s
cat > CMakeLists.txt <<EOF
cmake_minimum_required(VERSION 3.16)
project(tv_fixture CXX ASM)
set(CMAKE_CXX_STANDARD 20)
set(COMPONENT_LIB tv_fixture)
file(GLOB objects "*.o")
add_executable(tv_fixture "$here/fixture.cpp" "$port/components/mod_loader/mod_loader.cpp" \${objects} assets.s
  "$port/main/stackchan_widgets.cpp" "$expr/drawer_model.cpp" "$expr/mini_canvas.cpp"
  "$expr/expression.cpp" "$expr/localization.cpp")
target_compile_options(tv_fixture PRIVATE -Wno-attributes -ffunction-sections -fdata-sections -O1)
target_link_options(tv_fixture PRIVATE -Wl,--gc-sections)
target_include_directories(tv_fixture PRIVATE "$port/components/mod_loader/include" "$m3" "$fw/abi/include" "$fw/core/include" "$fw/sdk/core/include" "$fw/runtime" "$expr/include" "$port/main")
include("$port/shapo-ui.cmake")
EOF
cmake -S . -B build > "$out/fixture-build.log"
cmake --build build -j1 >> "$out/fixture-build.log" 2>&1
python3 -m http.server 18765 --bind 127.0.0.1 --directory "$out" > "$out/http.log" 2>&1 &
pid=$!
sleep .3
kill -0 "$pid"
./build/tv_fixture "$out" | tee "$out/fixture.log"
cleanup
pid=""
python3 -m http.server 18765 --bind 127.0.0.1 --directory "$out/legacy" > "$out/legacy/http.log" 2>&1 &
pid=$!
sleep .3
kill -0 "$pid"
./build/tv_fixture "$out/legacy" --legacy | tee "$out/legacy/fixture.log"
