function(stackchan_shapogfx_ui target root)
    file(STRINGS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shapo-gfx.rev" pin LIMIT_COUNT 1)
    execute_process(COMMAND git -C "${root}" rev-parse --verify HEAD
        RESULT_VARIABLE git_result OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT git_result STREQUAL "0" OR NOT revision STREQUAL pin)
        message(FATAL_ERROR "ShapoGFX UI requires revision ${pin} at ${root}")
    endif()
    target_include_directories(${target} PUBLIC "${root}/include")
    file(GLOB gfx_sources "${root}/src/gfx2d/*.cpp" "${root}/src/gfx3d/*.cpp")
    target_sources(${target} PRIVATE ${gfx_sources})
    # Xtensa GCC 15 warns about the unused SpanTex reference in v1.36.2's
    # TexFmt::NONE rasterLoop. With the default perspective mode (1) that
    # specialization reads no texture fields. Recheck on the next pin.
    if(IDF_TARGET STREQUAL "esp32s3" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
       AND CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL 15.2.0)
        set_property(SOURCE "${root}/src/gfx3d/gfx3d.cpp" APPEND PROPERTY
            COMPILE_OPTIONS -Wno-error=maybe-uninitialized)
    endif()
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
