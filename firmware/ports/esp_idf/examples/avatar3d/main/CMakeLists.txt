file(GLOB gfx "vendor/src/gfx3d/*.cpp" "vendor/src/gfx2d/*.cpp")
idf_component_register(SRCS main.cpp ${gfx} INCLUDE_DIRS "vendor" PRIV_REQUIRES esp_timer m5stack__m5unified)
target_compile_definitions(${COMPONENT_LIB} PRIVATE SHAPOGFX_FORMAT_RGB565=1 SHAPOGFX2D_LVGL_FONT=0 SHAPOGFX2D_TEXT_EFFECT=0)

set_source_files_properties(${gfx} PROPERTIES COMPILE_OPTIONS "-Wno-error=missing-field-initializers")
