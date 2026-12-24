#!/bin/bash
set -eu
ref=../../components/expression
g++ -std=c++17 -O1 -DSHAPOGFX2D_TEXT_EFFECT=0 -DSHAPOGFX_FORMAT_RGB565=1 -DSHAPOGFX2D_LVGL_FONT=0 -Imain/vendor main/vendor/src/gfx3d/*.cpp main/vendor/src/gfx2d/*.cpp -I"$ref/include" preview.cpp "$ref/expression.cpp" -o preview
./preview
