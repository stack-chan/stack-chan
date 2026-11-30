cmake_minimum_required(VERSION 3.22)
project(installed_mod_test LANGUAGES C CXX)
set(root "${CMAKE_CURRENT_LIST_DIR}/../..")
set(components "${root}/components")
add_subdirectory("${root}/.wasm3/source" wasm3 EXCLUDE_FROM_ALL)
add_subdirectory("${components}/speech/tests" speech)
find_package(ZLIB REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(expression "${components}/expression")
set(avds "${root}/../core/expression/avds")
set(assets "${expression}/sprites.bin" "${expression}/face_masks.bin" "${expression}/drawer_font.bin")
list(APPEND assets "${expression}/balloon.bin")
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded_assets.c")
add_custom_command(OUTPUT "${embedded}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/embed.py" "${embedded}" ${assets}
    DEPENDS ${assets} "${CMAKE_CURRENT_LIST_DIR}/embed.py" VERBATIM)
add_executable(installed_mod_test "${root}/main/stackchan_mp3.cpp" "${root}/main/stackchan_dictionary.cpp" "${root}/../firmware/vendor/stackchan-voice/src/aqk2r_compat.c" "${root}/../firmware/vendor/stackchan-voice/src/aq_synth.c" "${embedded}" "${expression}/drawer_model.cpp" "${expression}/localization.cpp" "${expression}/mini_canvas.cpp" "${expression}/expression.cpp" "${expression}/face_design.cpp" harness.cpp lighting.cpp "${root}/main/stackchan_mod_installed.cpp"
    "${components}/mod_loader/mod_loader.cpp" "${components}/voice/voice.cpp"
    "${components}/speech/formant_tts.cpp")
target_compile_definitions(installed_mod_test PRIVATE STACKCHAN_TEST_DICTIONARY="${root}/../firmware/vendor/stackchan-voice/data/stackchan-ja.aqd")
target_compile_features(installed_mod_test PRIVATE cxx_std_20)
target_sources(installed_mod_test PRIVATE "${expression}/image_avatar.cpp" "${expression}/balloon.cpp" "${expression}/avatar.cpp"
    "${avds}/avds-engine.c" "${avds}/avds-render.c")
target_include_directories(installed_mod_test PRIVATE "${avds}")
target_sources(installed_mod_test PRIVATE "${avds}/avds-raster.c" "${avds}/avds-raster-standalone.c")
target_include_directories(installed_mod_test PRIVATE "${root}/.dr_libs" "${root}/../firmware/vendor/stackchan-voice/include" ports "${root}/main"
    "${components}/mod_loader/include" "${components}/mod_host/include" "${components}/voice/include"
    "${components}/speech/include" "${components}/expression/include" "${components}/robot_io/include"
    "${root}/sdk/include")
target_compile_definitions(m3 PRIVATE d_m3HasGasMetering=1 d_m3MaxLinearMemoryPages=8 d_m3MaxNativeStack=16384)
if(CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    target_compile_options(m3 PRIVATE -O2 -foptimize-sibling-calls)
endif()
target_sources(installed_mod_test PRIVATE "${root}/../core/mod/package.cpp"
    "${root}/../host/runtime/mod_slots.cpp" "${root}/../host/runtime/installed_mod.cpp"
    "${root}/../host/targets/esp_idf/mod_partitions.cpp")
target_include_directories(installed_mod_test PRIVATE "${components}/mod_loader/tests/esp")
target_link_libraries(installed_mod_test PRIVATE jtts m3 ZLIB::ZLIB)
if(MSVC)
    target_compile_options(installed_mod_test PRIVATE /UNDEBUG)
else()
    target_compile_options(installed_mod_test PRIVATE -UNDEBUG)
endif()

enable_testing()
add_subdirectory("${root}/../core/conversation/tests" conversation-core)
add_test(NAME standalone-sdk COMMAND "${Python3_EXECUTABLE}" "${root}/sdk/tests/standalone.py")
add_executable(wifi_store_test wifi_store/store_test.cpp)
target_include_directories(wifi_store_test PRIVATE "wifi_store" "${root}/main")
target_compile_features(wifi_store_test PRIVATE cxx_std_17)
add_test(NAME wifi-store COMMAND wifi_store_test)
add_executable(wifi_setup_test wifi_setup.cpp)
target_include_directories(wifi_setup_test PRIVATE "${root}/main")
target_compile_features(wifi_setup_test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(wifi_store_test PRIVATE /UNDEBUG)
    target_compile_options(wifi_setup_test PRIVATE /UNDEBUG)
else()
    target_compile_options(wifi_store_test PRIVATE -UNDEBUG)
    target_compile_options(wifi_setup_test PRIVATE -UNDEBUG)
endif()
add_test(NAME wifi-setup COMMAND wifi_setup_test)

add_test(NAME installed-mod-boot-slots COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/boot_slots.py" "$<TARGET_FILE:installed_mod_test>")

add_executable(default_behavior_test "${root}/packages/default_behavior/wasm3_test.cpp"
    "${components}/mod_loader/mod_loader.cpp" "${expression}/localization.cpp")
target_compile_features(default_behavior_test PRIVATE cxx_std_17)
target_include_directories(default_behavior_test PRIVATE "${components}/mod_loader/include"
    "${expression}/include" "${root}/.wasm3/source" "${root}/sdk/include")
target_link_libraries(default_behavior_test PRIVATE m3)
if(MSVC)
    target_compile_options(default_behavior_test PRIVATE /UNDEBUG)
else()
    target_compile_options(default_behavior_test PRIVATE -UNDEBUG)
endif()
set(default_package "${CMAKE_CURRENT_BINARY_DIR}/default-behavior.scmod")
add_test(NAME package-default-behavior COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${root}/packages/default_behavior/mod.cpp" -o "${default_package}")
set_tests_properties(package-default-behavior PROPERTIES FIXTURES_SETUP default_package)
add_test(NAME default-behavior COMMAND default_behavior_test "${default_package}")
set_tests_properties(default-behavior PROPERTIES FIXTURES_REQUIRED default_package)

if(STACKCHAN_LVGL_SOURCE)
    set(LV_CONF_SKIP ON CACHE BOOL "" FORCE)
    set(LV_BUILD_USE_KCONFIG OFF CACHE BOOL "" FORCE)
    add_subdirectory("${STACKCHAN_LVGL_SOURCE}" lvgl EXCLUDE_FROM_ALL)
    target_sources(installed_mod_test PRIVATE launcher_render.cpp timeline_render.cpp "${root}/main/stackchan_timelines.cpp" widget_render.cpp "${root}/main/stackchan_widgets.cpp")
    target_compile_definitions(installed_mod_test PRIVATE STACKCHAN_TEST_WIDGET_RENDER=1)
    target_link_libraries(installed_mod_test PRIVATE lvgl::lvgl)
    add_test(NAME timeline-mod COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/widget_sessions.py" "$<TARGET_FILE:installed_mod_test>" --timeline)
    add_test(NAME animation-timeline COMMAND installed_mod_test --timeline-render)
    add_test(NAME widget-projection COMMAND installed_mod_test --widget-render)
endif()

add_test(NAME widget-session-events COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/widget_sessions.py" "$<TARGET_FILE:installed_mod_test>")

add_executable(drawer_screen_test "${root}/packages/drawer_screen/wasm3_test.cpp"
    "${components}/mod_loader/mod_loader.cpp")
target_compile_features(drawer_screen_test PRIVATE cxx_std_17)
target_include_directories(drawer_screen_test PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source")
target_link_libraries(drawer_screen_test PRIVATE m3)
if(MSVC)
    target_compile_options(drawer_screen_test PRIVATE /UNDEBUG)
else()
    target_compile_options(drawer_screen_test PRIVATE -UNDEBUG)
endif()
set(drawer_package "${CMAKE_CURRENT_BINARY_DIR}/drawer-screen.scmod")
add_test(NAME package-drawer-screen COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${root}/packages/drawer_screen/mod.cpp" -o "${drawer_package}")
set_tests_properties(package-drawer-screen PROPERTIES FIXTURES_SETUP drawer_package)
add_test(NAME drawer-screen COMMAND drawer_screen_test "${drawer_package}")
set_tests_properties(drawer-screen PROPERTIES FIXTURES_REQUIRED drawer_package)

add_executable(package_policy "${root}/../core/mod/package.cpp" "${root}/../core/mod/tests/package.cpp")
target_compile_features(package_policy PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(package_policy PRIVATE /UNDEBUG)
else()
    target_compile_options(package_policy PRIVATE -UNDEBUG)
endif()
add_test(NAME package-policy COMMAND package_policy)
