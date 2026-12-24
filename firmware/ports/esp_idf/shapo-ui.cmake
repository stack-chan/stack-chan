function(stackchan_shapogfx_ui target root)
    file(STRINGS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shapo-gfx.rev" pin LIMIT_COUNT 1)
    execute_process(COMMAND git -C "${root}" rev-parse --verify HEAD
        RESULT_VARIABLE git_result OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT git_result STREQUAL "0" OR NOT revision STREQUAL pin)
        message(FATAL_ERROR "ShapoGFX UI requires a v1.23.0 checkout (${pin}) at ${root}")
    endif()
    target_include_directories(${target} PUBLIC "${root}/include")
    target_sources(${target} PRIVATE
        "${root}/src/gfx3d/gfx3d.cpp"
        "${root}/src/gfx2d/graphics2d.cpp" "${root}/src/gfx2d/images.cpp"
        "${root}/src/gfx2d/lvfont.cpp" "${root}/src/gfx2d/rig.cpp" "${root}/src/gfx2d/shapes.cpp"
        "${root}/src/gfx2d/text_effect.cpp" "${root}/src/gfx2d/vg.cpp")
    target_compile_definitions(${target} PUBLIC STACKCHAN_SHAPOGFX_UI=1
        SHAPOGFX_FORMAT_RGB565=1 SHAPOGFX_FORMAT_RGB565_SWAPPED=0 SHAPOGFX_FORMAT_GRAY1=0
        SHAPOGFX_FORMAT_RGB444=0 SHAPOGFX_FORMAT_ARGB4444=0 SHAPOGFX2D_LVGL_FONT=0
        SHAPOGFX2D_TRANSFORM=0 SHAPOGFX2D_ANTIALIAS=0 SHAPOGFX2D_RIG=0
        SHAPOGFX2D_TEXT_EFFECT=0)
endfunction()

if(NOT STACKCHAN_SHAPOGFX_SOURCE)
    set(STACKCHAN_SHAPOGFX_SOURCE "$ENV{STACKCHAN_SHAPOGFX_SOURCE}")
    if(NOT STACKCHAN_SHAPOGFX_SOURCE)
        set(STACKCHAN_SHAPOGFX_SOURCE "${CMAKE_CURRENT_LIST_DIR}/.shapo-gfx")
    endif()
endif()
stackchan_shapogfx_ui(${COMPONENT_LIB} "${STACKCHAN_SHAPOGFX_SOURCE}")
