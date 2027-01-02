#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
gfx=${STACKCHAN_SHAPOGFX_SOURCE:-.shapo-gfx}
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
g++ -std=c++17 -I../../abi/include ../../libraries/shapoui/component_tree_test.cpp -o "$build/component_tree"
"$build/component_tree"
flags=(-std=c++17 -ffunction-sections -fdata-sections -I"$gfx/include"
       -DSHAPOGFX_FORMAT_RGB565=1 -DSHAPOGFX_FORMAT_RGB565_SWAPPED=0 -DSHAPOGFX_FORMAT_GRAY1=0
       -DSHAPOGFX_FORMAT_RGB444=0 -DSHAPOGFX_FORMAT_ARGB4444=0 -DSHAPOGFX2D_LVGL_FONT=0
       -DSHAPOGFX2D_TRANSFORM=0 -DSHAPOGFX2D_ANTIALIAS=0 -DSHAPOGFX2D_RIG=0 -DSHAPOGFX2D_TEXT_EFFECT=0)
g++ "${flags[@]}" ../../libraries/shapoui/test.cpp "$gfx"/src/gfx2d/*.cpp -o "$build/standalone"
"$build/standalone"
g++ "${flags[@]}" ../../libraries/shapoui/composite.cpp "$gfx"/src/gfx{2,3}d/*.cpp -o "$build/composite"
if [[ ${1:-} == --frames ]]; then
    "$build/composite" --frames
    exit
fi
"$build/composite"
expr=components/expression
for font in settings_font drawer_font balloon task_indicator sprites; do
    (cd "$expr" && ld -r -b binary "$font.bin" -o "$build/$font.o")
done
g++ "${flags[@]}" -DSTACKCHAN_SHAPOGFX_UI=1 -I"$expr/include" -I../../abi/include tests/shapoui_display.cpp \
    -Imain "${WIDGET_SOURCE:-main/stackchan_widgets.cpp}" "$expr"/{drawer_model,expression,localization,mini_canvas,balloon}.cpp \
    "$gfx"/src/gfx2d/*.cpp "$build"/*.o -Wl,--gc-sections,-z,noexecstack -o "$build/display"
"$build/display" "$@"
