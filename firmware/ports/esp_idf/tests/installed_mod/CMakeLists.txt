cmake_minimum_required(VERSION 3.22)
project(installed_mod_test LANGUAGES C CXX)
set(root "${CMAKE_CURRENT_LIST_DIR}/../..")
set(firmware "${root}/../..")
set(components "${root}/components")
add_subdirectory("${root}/.wasm3/source" wasm3 EXCLUDE_FROM_ALL)
add_subdirectory("${components}/speech/tests" speech)
find_package(ZLIB REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(expression "${components}/expression")
set(avds "${firmware}/core/expression/avds")
set(assets "${expression}/sprites.bin" "${expression}/face_masks.bin" "${expression}/drawer_font.bin")
list(APPEND assets "${expression}/balloon.bin" "${expression}/task_indicator.bin")
list(APPEND assets "${expression}/settings_font.bin")
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded_assets.c")
add_custom_command(OUTPUT "${embedded}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/embed.py" "${embedded}" ${assets}
    DEPENDS ${assets} "${CMAKE_CURRENT_LIST_DIR}/embed.py" VERBATIM)
add_executable(installed_mod_test "${firmware}/runtime/stackchan_mp3.cpp" "${root}/main/stackchan_dictionary.cpp" "${firmware}/vendor/stackchan-voice/src/aqk2r_compat.c" "${firmware}/vendor/stackchan-voice/src/aq_synth.c" "${embedded}" "${expression}/drawer_model.cpp" "${expression}/localization.cpp" "${expression}/mini_canvas.cpp" "${expression}/expression.cpp" "${expression}/face_design.cpp" harness.cpp lighting.cpp scene_motion.cpp
    "${components}/mod_loader/mod_loader.cpp" "${components}/voice/voice.cpp"
    "${components}/speech/formant_tts.cpp")
target_compile_definitions(installed_mod_test PRIVATE STACKCHAN_TEST_DICTIONARY="${firmware}/vendor/stackchan-voice/data/stackchan-ja.aqd")
target_compile_features(installed_mod_test PRIVATE cxx_std_20)
target_sources(installed_mod_test PRIVATE "${expression}/image_avatar.cpp" "${expression}/balloon.cpp" "${expression}/avatar.cpp"
    "${avds}/avds-engine.c" "${avds}/avds-render.c")
target_include_directories(installed_mod_test PRIVATE "${avds}" "${firmware}/core")
target_sources(installed_mod_test PRIVATE "${avds}/avds-raster.c" "${avds}/avds-raster-standalone.c")
target_include_directories(installed_mod_test PRIVATE "${root}/.dr_libs" "${firmware}/vendor/stackchan-voice/include" ports "${root}/main"
    "${firmware}/runtime" "${root}/target"
    "${components}/mod_loader/include" "${components}/mod_host/include" "${components}/voice/include"
    "${components}/speech/include" "${components}/expression/include" "${components}/robot_io/include"
    "${firmware}/abi/include" "${firmware}/core" "${firmware}/core/include")
target_compile_definitions(m3 PRIVATE d_m3UseDispatchLoop=1 d_m3HasGasMetering=1 d_m3MaxLinearMemoryPages=8 d_m3MaxNativeStack=16384)
if(MINGW AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION MATCHES "^16[.]1[.]")
    # MinGW GCC 16.1 crashes in wasm3 op_If_s when exporting the default MOD's
    # settings screens at -O2. Keep the bounded dispatch loop for this host.
    target_compile_options(m3 PRIVATE -O1)
elseif(CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    target_compile_options(m3 PRIVATE -O2 -foptimize-sibling-calls)
endif()
target_sources(installed_mod_test PRIVATE "${firmware}/core/mod/package.cpp"
    "${firmware}/runtime/mod_slots.cpp" "${firmware}/runtime/installed_mod.cpp" "${firmware}/runtime/audio_channels.cpp" "${firmware}/runtime/installed_scene.cpp" "${firmware}/core/scene/scene.c"
    "${root}/target/mod_partitions.cpp")
target_include_directories(installed_mod_test PRIVATE "${root}/tests/stubs/esp_idf")
target_link_libraries(installed_mod_test PRIVATE jtts m3 ZLIB::ZLIB)
if(MSVC)
    target_compile_options(installed_mod_test PRIVATE /UNDEBUG)
else()
    target_compile_options(installed_mod_test PRIVATE -UNDEBUG)
endif()

enable_testing()
target_sources(installed_mod_test PRIVATE websocket_release.cpp
    "${root}/target/stackchan_websocket.cpp")
target_include_directories(installed_mod_test BEFORE PRIVATE ../websocket_connections/ports)
find_package(Threads REQUIRED)
target_link_libraries(installed_mod_test PRIVATE Threads::Threads)
set(websocket_guest "${CMAKE_CURRENT_BINARY_DIR}/websocket-lifecycle.scmod")
add_test(NAME package-websocket-lifecycle COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${CMAKE_CURRENT_LIST_DIR}/websocket_lifecycle_mod.cpp" -o "${websocket_guest}")
set_tests_properties(package-websocket-lifecycle PROPERTIES FIXTURES_SETUP websocket_lifecycle)
add_test(NAME installed-websocket-lifecycle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    "$<TARGET_FILE:installed_mod_test>" --websocket-lifecycle "${websocket_guest}")
set_tests_properties(installed-websocket-lifecycle PROPERTIES FIXTURES_REQUIRED websocket_lifecycle)
add_subdirectory(../websocket_connections websocket_connections)
add_test(NAME package-scene-pose COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/scene_pose/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/scene-pose.scmod")
set_tests_properties(package-scene-pose PROPERTIES FIXTURES_SETUP scene_pose_package)
add_test(NAME installed-scene-pose COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    "$<TARGET_FILE:installed_mod_test>" --scene-pose "${CMAKE_CURRENT_BINARY_DIR}/scene-pose.scmod")
set_tests_properties(installed-scene-pose PROPERTIES FIXTURES_REQUIRED scene_pose_package)
add_test(NAME package-scene-tap COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build --std c++20
    "${firmware}/packages/probes/scene_tap/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/scene-tap.scmod")
set_tests_properties(package-scene-tap PROPERTIES FIXTURES_SETUP scene_tap_package)
add_test(NAME installed-scene-tap COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    "$<TARGET_FILE:installed_mod_test>" --scene-tap "${CMAKE_CURRENT_BINARY_DIR}/scene-tap.scmod")
set_tests_properties(installed-scene-tap PROPERTIES FIXTURES_REQUIRED scene_tap_package)
add_test(NAME package-scene-events COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build --std c++20
    "${CMAKE_CURRENT_LIST_DIR}/scene_mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/scene-events.scmod")
set_tests_properties(package-scene-events PROPERTIES FIXTURES_SETUP scene_events_package)
add_test(NAME installed-scene-events COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    "$<TARGET_FILE:installed_mod_test>" --scene-events "${CMAKE_CURRENT_BINARY_DIR}/scene-events.scmod")
set_tests_properties(installed-scene-events PROPERTIES FIXTURES_REQUIRED scene_events_package)

set(STACKCHAN_WEBRTC_SOLUTION "${root}/.webrtc" CACHE PATH "ESP WebRTC solution used by the device")
set(STACKCHAN_LIVE_CJSON "$ENV{IDF_PATH}/components/json/cJSON" CACHE PATH "cJSON source used for the native signaling test")
if(EXISTS "${STACKCHAN_WEBRTC_SOLUTION}/components/esp_peer/include/esp_peer.h" AND EXISTS "${STACKCHAN_LIVE_CJSON}/cJSON.c")
    set(live_peer "${root}/components/live_peer")
    add_executable(live_signaling "${live_peer}/tests/conversation.cpp" "${live_peer}/live_peer.cpp"
        "${live_peer}/live_conversation.cpp" "${live_peer}/live_signaling.cpp" "${STACKCHAN_LIVE_CJSON}/cJSON.c")
    target_include_directories(live_signaling PRIVATE "${live_peer}/include"
        "${STACKCHAN_WEBRTC_SOLUTION}/components/esp_peer/include" "${STACKCHAN_LIVE_CJSON}")
    target_compile_features(live_signaling PRIVATE cxx_std_17)
    target_compile_options(live_signaling PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
    add_test(NAME live-signaling-contract COMMAND live_signaling)
    add_executable(live_decisions "${firmware}/packages/examples/openai_live_webrtc/decisions_test.cpp"
        "${components}/mod_loader/mod_loader.cpp" "${STACKCHAN_LIVE_CJSON}/cJSON.c")
    target_include_directories(live_decisions PRIVATE "${firmware}/abi/include" "${live_peer}/include"
        "${components}/mod_loader/include" "${root}/.wasm3/source" "${STACKCHAN_LIVE_CJSON}")
    target_compile_features(live_decisions PRIVATE cxx_std_17)
    target_compile_options(live_decisions PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
    target_sources(live_decisions PRIVATE "${firmware}/core/scene/scene.c")
    target_link_libraries(live_decisions PRIVATE m3)
    add_test(NAME package-live-decisions COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${firmware}/packages/examples/openai_live_webrtc/decisions/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/live-decisions.scmod")
    set_tests_properties(package-live-decisions PROPERTIES FIXTURES_SETUP live_decisions_package)
    add_test(NAME live-decisions-guest COMMAND live_decisions "${CMAKE_CURRENT_BINARY_DIR}/live-decisions.scmod")
    set_tests_properties(live-decisions-guest PROPERTIES FIXTURES_REQUIRED live_decisions_package)
    add_executable(live_reactions "${firmware}/packages/examples/openai_live_webrtc/reactions_test.cpp" "${STACKCHAN_LIVE_CJSON}/cJSON.c")
    target_include_directories(live_reactions PRIVATE "${firmware}/abi/include" "${firmware}/sdk/core/include" "${live_peer}/include" "${STACKCHAN_LIVE_CJSON}")
    target_compile_features(live_reactions PRIVATE cxx_std_17)
    target_compile_options(live_reactions PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
    add_test(NAME live-reaction-order COMMAND live_reactions)
endif()
add_executable(live_guest "${firmware}/packages/examples/openai_live_webrtc/wasm3_test.cpp" "${components}/mod_loader/mod_loader.cpp")
target_include_directories(live_guest PRIVATE "${firmware}/abi/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
target_compile_features(live_guest PRIVATE cxx_std_17)
target_compile_options(live_guest PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
target_link_libraries(live_guest PRIVATE m3)
add_test(NAME package-live COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/openai_live_webrtc/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/live.scmod")
set_tests_properties(package-live PROPERTIES FIXTURES_SETUP live_package)
add_test(NAME live-drawer-guest COMMAND live_guest "${CMAKE_CURRENT_BINARY_DIR}/live.scmod")
set_tests_properties(live-drawer-guest PROPERTIES FIXTURES_REQUIRED live_package)
add_executable(live_delegations_test "${root}/components/live_peer/tests/delegations.cpp")
target_compile_features(live_delegations_test PRIVATE cxx_std_17)
target_include_directories(live_delegations_test PRIVATE "${firmware}/abi/include" "${root}/components/live_peer/include")
target_compile_options(live_delegations_test PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
add_test(NAME live-client-delegation COMMAND live_delegations_test)
if(UNIX)
    add_subdirectory("${root}/tests/sd_card" sd_card)
    add_test(NAME mimic-mdns-multicast COMMAND "${Python3_EXECUTABLE}" "${components}/dnssd/tests/multicast.py")
    add_executable(mimic_guests "${components}/dnssd/tests/mimic_guests.cpp" "${components}/mod_loader/mod_loader.cpp")
    target_include_directories(mimic_guests PRIVATE "${firmware}/abi/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
    target_compile_features(mimic_guests PRIVATE cxx_std_20)
    target_compile_options(mimic_guests PRIVATE -UNDEBUG)
    target_link_libraries(mimic_guests PRIVATE m3)
    foreach(role mimic_main mimic_follow)
        add_test(NAME package-${role} COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
            "${firmware}/packages/examples/${role}/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/${role}.scmod")
        set_tests_properties(package-${role} PROPERTIES FIXTURES_SETUP ${role})
    endforeach()
    add_test(NAME mimic-paired-guests COMMAND mimic_guests "${CMAKE_CURRENT_BINARY_DIR}/mimic_main.scmod"
        "${CMAKE_CURRENT_BINARY_DIR}/mimic_follow.scmod")
    set_tests_properties(mimic-paired-guests PROPERTIES FIXTURES_REQUIRED "mimic_main;mimic_follow")
endif()
add_executable(beacon_packet "${root}/tests/beacon_packet.cpp")
add_executable(beacon_lifecycle "${root}/tests/beacon_lifecycle.cpp")
add_executable(beacon_guests "${root}/tests/beacon_guests.cpp" "${components}/mod_loader/mod_loader.cpp")
target_include_directories(beacon_guests PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source")
target_link_libraries(beacon_guests PRIVATE m3)
add_executable(beacon_speech "${root}/tests/beacon_speech.cpp" "${components}/mod_loader/mod_loader.cpp"
    "${components}/speech/formant_tts.cpp" "${components}/voice/voice.cpp")
target_include_directories(beacon_speech PRIVATE "${components}/mod_loader/include"
    "${components}/speech/include" "${components}/voice/include" "${root}/.wasm3/source" "${firmware}/abi/include" "${firmware}/core/include")
target_link_libraries(beacon_speech PRIVATE m3 jtts)
target_compile_features(beacon_speech PRIVATE cxx_std_20)
add_test(NAME beacon-speech COMMAND beacon_speech "${CMAKE_CURRENT_BINARY_DIR}/beacon_scanner.scmod")
set_tests_properties(beacon-speech PROPERTIES FIXTURES_REQUIRED beacon_scanner)
foreach(target beacon_packet beacon_lifecycle beacon_guests beacon_speech)
    target_include_directories(${target} PRIVATE "${firmware}/abi/include")
    target_compile_features(${target} PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(${target} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
endforeach()
add_test(NAME beacon-packet COMMAND beacon_packet)
add_test(NAME beacon-lifecycle COMMAND beacon_lifecycle)
foreach(role beacon_advertiser beacon_scanner)
    set(${role} "${CMAKE_CURRENT_BINARY_DIR}/${role}.scmod")
    add_test(NAME package-${role} COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${firmware}/packages/examples/${role}/mod.cpp" -o "${${role}}")
    set_tests_properties(package-${role} PROPERTIES FIXTURES_SETUP ${role})
endforeach()
add_test(NAME beacon-guests COMMAND beacon_guests "${beacon_advertiser}" "${beacon_scanner}")
set_tests_properties(beacon-guests PROPERTIES FIXTURES_REQUIRED "beacon_advertiser;beacon_scanner")
add_executable(cheerup_ble_guest cheerup_ble.cpp "${components}/mod_loader/mod_loader.cpp")
target_compile_features(cheerup_ble_guest PRIVATE cxx_std_17)
target_include_directories(cheerup_ble_guest PRIVATE "${firmware}/abi/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
target_link_libraries(cheerup_ble_guest PRIVATE m3)
if(MSVC)
    target_compile_options(cheerup_ble_guest PRIVATE /UNDEBUG)
else()
    target_compile_options(cheerup_ble_guest PRIVATE -UNDEBUG)
endif()
add_test(NAME package-cheerup-ble COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/cheerup_ble_lite/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/cheerup_ble.scmod")
set_tests_properties(package-cheerup-ble PROPERTIES FIXTURES_SETUP cheerup_ble)
add_test(NAME cheerup-ble-guest COMMAND cheerup_ble_guest "${CMAKE_CURRENT_BINARY_DIR}/cheerup_ble.scmod"
    "${firmware}/ports/moddable/mods/examples/cheerup_ble_lite/assets/01-yay.wav")
set_tests_properties(cheerup-ble-guest PROPERTIES FIXTURES_REQUIRED cheerup_ble)
add_executable(mediapipe_ble_guest mediapipe_ble.cpp "${components}/mod_loader/mod_loader.cpp")
target_compile_features(mediapipe_ble_guest PRIVATE cxx_std_17)
target_include_directories(mediapipe_ble_guest PRIVATE "${firmware}/abi/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
target_link_libraries(mediapipe_ble_guest PRIVATE m3)
if(MSVC)
    target_compile_options(mediapipe_ble_guest PRIVATE /UNDEBUG)
else()
    target_compile_options(mediapipe_ble_guest PRIVATE -UNDEBUG)
endif()
add_test(NAME package-mediapipe-ble COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/mediapipe_ble/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/mediapipe_ble.scmod")
set_tests_properties(package-mediapipe-ble PROPERTIES FIXTURES_SETUP mediapipe_ble)
add_test(NAME mediapipe-ble-guest COMMAND mediapipe_ble_guest "${CMAKE_CURRENT_BINARY_DIR}/mediapipe_ble.scmod")
set_tests_properties(mediapipe-ble-guest PROPERTIES FIXTURES_REQUIRED mediapipe_ble)
if(EXISTS "$ENV{IDF_PATH}/components/json/cJSON/cJSON.c")
    set(json "$ENV{IDF_PATH}/components/json/cJSON")
    add_library(local_peer_fixture STATIC "${firmware}/runtime/local_peer/peer.cpp" "${json}/cJSON.c")
    target_compile_features(local_peer_fixture PUBLIC cxx_std_20)
    target_include_directories(local_peer_fixture PUBLIC "${firmware}/runtime" "${firmware}/abi/include" PRIVATE "${json}")
    add_executable(peer_session_test "${components}/local_peer/tests/session.cpp")
    target_link_libraries(peer_session_test PRIVATE local_peer_fixture)
    add_executable(peer_hello_test "${components}/local_peer/tests/hello.cpp" "${components}/mod_loader/mod_loader.cpp")
    target_include_directories(peer_hello_test PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source")
    target_link_libraries(peer_hello_test PRIVATE local_peer_fixture m3)
    foreach(target peer_session_test peer_hello_test)
        if(MSVC)
            target_compile_options(${target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
    set(peer_package "${CMAKE_CURRENT_BINARY_DIR}/local-peer-hello.scmod")
    add_test(NAME local-peer-session COMMAND peer_session_test)
    add_test(NAME package-local-peer COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${firmware}/packages/examples/local_peer_hello/mod.cpp" -o "${peer_package}")
    set_tests_properties(package-local-peer PROPERTIES FIXTURES_SETUP local_peer_package)
    add_test(NAME local-peer-hello COMMAND peer_hello_test "${peer_package}")
    set_tests_properties(local-peer-hello PROPERTIES FIXTURES_REQUIRED local_peer_package)
endif()

add_subdirectory("${firmware}/core/conversation/tests" conversation-core)
add_test(NAME standalone-sdk COMMAND "${Python3_EXECUTABLE}" "${firmware}/sdk/tests/standalone.py")
add_executable(wifi_store_test wifi_store/store_test.cpp)
target_include_directories(wifi_store_test PRIVATE "wifi_store" "${root}/main" "${firmware}/abi/include")
target_compile_features(wifi_store_test PRIVATE cxx_std_17)
add_test(NAME wifi-store COMMAND wifi_store_test)
add_executable(wifi_setup_test wifi_setup.cpp)
target_include_directories(wifi_setup_test PRIVATE "${root}/main" "${firmware}/abi/include")
target_compile_features(wifi_setup_test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(wifi_store_test PRIVATE /UNDEBUG)
    target_compile_options(wifi_setup_test PRIVATE /UNDEBUG)
else()
    target_compile_options(wifi_store_test PRIVATE -UNDEBUG)
    target_compile_options(wifi_setup_test PRIVATE -UNDEBUG)
endif()
add_test(NAME wifi-setup COMMAND wifi_setup_test)

add_executable(mcp_wasm_test "${root}/tests/http_server/mcp_wasm.cpp" "${root}/main/stackchan_mod_server.cpp"
    "${components}/mod_loader/mod_loader.cpp")
target_compile_features(mcp_wasm_test PRIVATE cxx_std_20)
target_include_directories(mcp_wasm_test PRIVATE "${root}/tests/http_server/ports" "${firmware}/abi/include"
    "${firmware}/core/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
set(web_voice "${firmware}/vendor/stackchan-voice")
function(with_voice_dictionary target)
    target_sources(${target} PRIVATE "${root}/main/stackchan_dictionary.cpp"
        "${web_voice}/src/aqk2r_compat.c" "${web_voice}/src/aq_synth.c")
    target_include_directories(${target} PRIVATE "${web_voice}/include")
    target_compile_definitions(${target} PRIVATE STACKCHAN_TEST_DICTIONARY="${web_voice}/data/stackchan-ja.aqd")
endfunction()
with_voice_dictionary(mcp_wasm_test)
target_link_libraries(mcp_wasm_test PRIVATE m3)
if(MSVC)
    target_compile_options(mcp_wasm_test PRIVATE /UNDEBUG)
else()
    target_compile_options(mcp_wasm_test PRIVATE -UNDEBUG)
endif()
foreach(package IN ITEMS mcp ai_stackchan_api)
    add_test(NAME package-${package} COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${firmware}/packages/examples/${package}/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/${package}.scmod")
    set_tests_properties(package-${package} PROPERTIES FIXTURES_SETUP ${package}_package)
endforeach()
add_test(NAME mcp-wasm3 COMMAND mcp_wasm_test "${CMAKE_CURRENT_BINARY_DIR}/mcp.scmod" "${CMAKE_CURRENT_BINARY_DIR}/ai_stackchan_api.scmod")
set_tests_properties(mcp-wasm3 PROPERTIES FIXTURES_REQUIRED "mcp_package;ai_stackchan_api_package")
find_program(HTTP_SERVICE_NODE node)
if(HTTP_SERVICE_NODE)
    add_test(NAME http-services-loopback COMMAND "${HTTP_SERVICE_NODE}" "${root}/tests/http_services_loopback.mjs"
        "${CMAKE_CURRENT_BINARY_DIR}/mcp.scmod" "${CMAKE_CURRENT_BINARY_DIR}/ai_stackchan_api.scmod" $<TARGET_FILE:mcp_wasm_test>)
    set_tests_properties(http-services-loopback PROPERTIES FIXTURES_REQUIRED "mcp_package;ai_stackchan_api_package")
endif()


add_test(NAME package-audio-channels COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${CMAKE_CURRENT_LIST_DIR}/audio_channels_mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/audio-channels.scmod")
set_tests_properties(package-audio-channels PROPERTIES FIXTURES_SETUP audio_channels_package)
add_test(NAME installed-mod-audio-channels COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    $<TARGET_FILE:installed_mod_test> --audio-channels "${CMAKE_CURRENT_BINARY_DIR}/audio-channels.scmod")
set_tests_properties(installed-mod-audio-channels PROPERTIES FIXTURES_REQUIRED audio_channels_package)

add_test(NAME installed-mod-boot-slots COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/boot_slots.py" "$<TARGET_FILE:installed_mod_test>")

add_executable(default_behavior_test "${firmware}/packages/default_behavior/wasm3_test.cpp"
    "${components}/mod_loader/mod_loader.cpp" "${expression}/localization.cpp")
target_compile_features(default_behavior_test PRIVATE cxx_std_17)
target_include_directories(default_behavior_test PRIVATE "${components}/mod_loader/include"
    "${expression}/include" "${root}/.wasm3/source" "${firmware}/abi/include" "${firmware}/core/include")
target_link_libraries(default_behavior_test PRIVATE m3)
if(MSVC)
    target_compile_options(default_behavior_test PRIVATE /UNDEBUG)
else()
    target_compile_options(default_behavior_test PRIVATE -UNDEBUG)
endif()
set(default_package "${CMAKE_CURRENT_BINARY_DIR}/default-behavior.scmod")
add_test(NAME package-default-behavior COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/default_behavior/mod.cpp" -o "${default_package}")
set_tests_properties(package-default-behavior PROPERTIES FIXTURES_SETUP default_package)
add_test(NAME default-behavior COMMAND default_behavior_test "${default_package}")
set_tests_properties(default-behavior PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME preference-server-exit COMMAND default_behavior_test "${default_package}" preference-exit)
set_tests_properties(preference-server-exit PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME startup-wifi-screen COMMAND default_behavior_test "${default_package}" boot-wifi)
set_tests_properties(startup-wifi-screen PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME startup-wifi-detached COMMAND default_behavior_test "${default_package}" boot-wifi-detached)
set_tests_properties(startup-wifi-detached PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME startup-failure-screen COMMAND default_behavior_test "${default_package}" startup-failure)
set_tests_properties(startup-failure-screen PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME startup-behavior-failure COMMAND default_behavior_test "${default_package}" startup-behavior-failure)
set_tests_properties(startup-behavior-failure PROPERTIES FIXTURES_REQUIRED default_package)
add_executable(startup_wifi_test "${root}/tests/startup_wifi_test.cpp")
target_compile_features(startup_wifi_test PRIVATE cxx_std_17)
target_include_directories(startup_wifi_test PRIVATE "${firmware}/abi/include")
target_compile_options(startup_wifi_test PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>")
add_test(NAME startup-wifi-policy COMMAND startup_wifi_test)

set(COMPONENT_LIB installed_mod_test)
include("${root}/shapo-ui.cmake")
target_sources(installed_mod_test PRIVATE launcher_render.cpp timeline_render.cpp "${root}/main/stackchan_timelines.cpp" widget_render.cpp "${root}/main/stackchan_widgets.cpp")
add_test(NAME timeline-mod COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/widget_sessions.py" "$<TARGET_FILE:installed_mod_test>" --timeline)
add_test(NAME animation-timeline COMMAND installed_mod_test --timeline-render)
add_test(NAME widget-projection COMMAND installed_mod_test --widget-render)
add_test(NAME startup-first-frame COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    "$<TARGET_FILE:installed_mod_test>" --startup-frame "${default_package}")
set_tests_properties(startup-first-frame PROPERTIES FIXTURES_REQUIRED default_package)
add_test(NAME settings-pixels COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/settings_pixels.py"
    "$<TARGET_FILE:default_behavior_test>" "$<TARGET_FILE:installed_mod_test>" "${default_package}")
set_tests_properties(settings-pixels PROPERTIES FIXTURES_REQUIRED default_package)
if(HTTP_SERVICE_NODE)
    add_test(NAME playground-pixels COMMAND "${Python3_EXECUTABLE}"
        "${firmware}/packages/examples/mini_app_ui_sample/pixels.py" "$<TARGET_FILE:installed_mod_test>" "${HTTP_SERVICE_NODE}")
endif()

add_test(NAME widget-session-events COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/widget_sessions.py" "$<TARGET_FILE:installed_mod_test>")
target_sources(installed_mod_test PRIVATE drawer_choices.cpp)
add_test(NAME drawer-choices COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/widget_sessions.py" "$<TARGET_FILE:installed_mod_test>" --drawer-choices)

add_executable(drawer_screen_test "${firmware}/packages/examples/drawer_screen/wasm3_test.cpp"
    "${components}/mod_loader/mod_loader.cpp")
target_compile_features(drawer_screen_test PRIVATE cxx_std_17)
target_include_directories(drawer_screen_test PRIVATE "${firmware}/abi/include" "${components}/mod_loader/include" "${root}/.wasm3/source")
target_link_libraries(drawer_screen_test PRIVATE m3)
if(MSVC)
    target_compile_options(drawer_screen_test PRIVATE /UNDEBUG)
else()
    target_compile_options(drawer_screen_test PRIVATE -UNDEBUG)
endif()
set(drawer_package "${CMAKE_CURRENT_BINARY_DIR}/drawer-screen.scmod")
add_test(NAME package-drawer-screen COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/drawer_screen/mod.cpp" -o "${drawer_package}")
set_tests_properties(package-drawer-screen PROPERTIES FIXTURES_SETUP drawer_package)
add_test(NAME drawer-screen COMMAND drawer_screen_test "${drawer_package}")
set_tests_properties(drawer-screen PROPERTIES FIXTURES_REQUIRED drawer_package)

add_executable(light_guest_test "${firmware}/packages/examples/light/wasm3_test.cpp" "${components}/mod_loader/mod_loader.cpp")
target_compile_features(light_guest_test PRIVATE cxx_std_17)
target_include_directories(light_guest_test PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source" "${firmware}/abi/include")
target_link_libraries(light_guest_test PRIVATE m3)
if(MSVC)
    target_compile_options(light_guest_test PRIVATE /UNDEBUG)
else()
    target_compile_options(light_guest_test PRIVATE -UNDEBUG)
endif()
set(light_package "${CMAKE_CURRENT_BINARY_DIR}/light.scmod")
add_test(NAME package-light COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/light/mod.cpp" -o "${light_package}")
set_tests_properties(package-light PROPERTIES FIXTURES_SETUP light_package)
add_test(NAME light-guest COMMAND light_guest_test "${light_package}")
set_tests_properties(light-guest PROPERTIES FIXTURES_REQUIRED light_package)

set(hand_props_package "${CMAKE_CURRENT_BINARY_DIR}/hand-props.scmod")
add_test(NAME package-hand-props COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/hand_props/mod.cpp" -o "${hand_props_package}")
set_tests_properties(package-hand-props PROPERTIES FIXTURES_SETUP hand_props_package)
add_test(NAME hand-props-guest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    $<TARGET_FILE:installed_mod_test> --hand-props "${hand_props_package}")
set_tests_properties(hand-props-guest PROPERTIES FIXTURES_REQUIRED hand_props_package)

set(hello_balloon_package "${CMAKE_CURRENT_BINARY_DIR}/hello-balloon.scmod")
add_test(NAME package-hello-balloon COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/hello_balloon/mod.cpp" -o "${hello_balloon_package}")
set_tests_properties(package-hello-balloon PROPERTIES FIXTURES_SETUP hello_balloon_package)
add_test(NAME hello-balloon-guest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    $<TARGET_FILE:installed_mod_test> --hello-balloon "${hello_balloon_package}")
set_tests_properties(hello-balloon-guest PROPERTIES FIXTURES_REQUIRED hello_balloon_package)

set(localized_drawer_package "${CMAKE_CURRENT_BINARY_DIR}/localized-drawer.scmod")
add_test(NAME package-localized-drawer COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/localized_drawer/mod.cpp" -o "${localized_drawer_package}")
set_tests_properties(package-localized-drawer PROPERTIES FIXTURES_SETUP localized_drawer_package)
add_test(NAME localized-drawer-guest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    $<TARGET_FILE:installed_mod_test> --localized-drawer "${localized_drawer_package}")
set_tests_properties(localized-drawer-guest PROPERTIES FIXTURES_REQUIRED localized_drawer_package)

target_sources(installed_mod_test PRIVATE face_guest.cpp)
set(face_package "${CMAKE_CURRENT_BINARY_DIR}/face.scmod")
add_test(NAME package-face COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
    build "${firmware}/packages/examples/face/mod.cpp" -o "${face_package}")
set_tests_properties(package-face PROPERTIES FIXTURES_SETUP face_package)
add_test(NAME face-guest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
    $<TARGET_FILE:installed_mod_test> --face "${face_package}")
set_tests_properties(face-guest PROPERTIES FIXTURES_REQUIRED face_package)

add_executable(package_policy "${firmware}/core/mod/package.cpp" "${firmware}/core/mod/tests/package.cpp")
target_compile_features(package_policy PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(package_policy PRIVATE /UNDEBUG)
else()
    target_compile_options(package_policy PRIVATE -UNDEBUG)
endif()
add_test(NAME package-policy COMMAND package_policy)

function(servo_example target package)
    set(example "${firmware}/packages/examples/${package}")
    add_executable(${target}_uart_test "${example}/uart_test.cpp" "${components}/mod_loader/mod_loader.cpp"
        "${components}/robot_io/servo_drivers.cpp" "${components}/robot_io/servo_packets.cpp"
        "${firmware}/core/motion/neck_trajectory.cpp")
    target_include_directories(${target}_uart_test PRIVATE "${firmware}/abi/include" "${components}/robot_io/include"
        "${components}/mod_loader/include" "${root}/.wasm3/source")
    target_compile_features(${target}_uart_test PRIVATE cxx_std_20)
    target_link_libraries(${target}_uart_test PRIVATE m3)
    if(MSVC)
        target_compile_options(${target}_uart_test PRIVATE /UNDEBUG)
    else()
        target_compile_options(${target}_uart_test PRIVATE -UNDEBUG)
    endif()
    string(REPLACE "_" "-" name "${package}")
    add_test(NAME package-${name} COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${example}/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/${package}.scmod")
    set_tests_properties(package-${name} PROPERTIES FIXTURES_SETUP ${target}_package)
    add_test(NAME ${name}-uart COMMAND ${target}_uart_test "${CMAKE_CURRENT_BINARY_DIR}/${package}.scmod"
        "${example}/original_uart.txt")
    set_tests_properties(${name}-uart PROPERTIES FIXTURES_REQUIRED ${target}_package)
endfunction()
servo_example(rs30x setup_rs30x)
servo_example(dynamixel dynamixel)
target_sources(installed_mod_test PRIVATE dynamixel_release.cpp
    "${components}/robot_io/servo_drivers.cpp" "${components}/robot_io/servo_packets.cpp"
    "${firmware}/core/motion/neck_trajectory.cpp")
target_compile_definitions(installed_mod_test PRIVATE DYNAMIXEL_ORACLE="${firmware}/packages/examples/dynamixel/original_uart.txt")
foreach(mode release partial)
    add_test(NAME dynamixel-installed-${mode} COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run.py"
        $<TARGET_FILE:installed_mod_test> --dynamixel-${mode} "${CMAKE_CURRENT_BINARY_DIR}/dynamixel.scmod")
    set_tests_properties(dynamixel-installed-${mode} PROPERTIES FIXTURES_REQUIRED dynamixel_package)
endforeach()
add_test(NAME package-dynamixel-baud COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/dynamixel/tests/change_baud.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/test-dynamixel-baud.scmod")
set_tests_properties(package-dynamixel-baud PROPERTIES FIXTURES_SETUP dxl_baud_package)
add_test(NAME dynamixel-baud-uart COMMAND dynamixel_uart_test "${CMAKE_CURRENT_BINARY_DIR}/test-dynamixel-baud.scmod"
    "${firmware}/packages/examples/dynamixel/original_baud_uart.txt")
set_tests_properties(dynamixel-baud-uart PROPERTIES FIXTURES_REQUIRED dxl_baud_package)

add_executable(chatgpt_interaction "${firmware}/packages/examples/chatgpt/interaction_test.cpp" "${components}/mod_loader/mod_loader.cpp")
with_voice_dictionary(chatgpt_interaction)
target_compile_features(chatgpt_interaction PRIVATE cxx_std_20)
target_include_directories(chatgpt_interaction PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source" "${firmware}/abi/include" "${firmware}/core/include")
target_link_libraries(chatgpt_interaction PRIVATE m3)
if(MSVC)
    target_compile_options(chatgpt_interaction PRIVATE /UNDEBUG)
else()
    target_compile_options(chatgpt_interaction PRIVATE -UNDEBUG)
endif()
add_test(NAME package-chatgpt COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/chatgpt/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/chatgpt.scmod")
set_tests_properties(package-chatgpt PROPERTIES FIXTURES_SETUP chatgpt_package)
add_test(NAME chatgpt-interaction COMMAND chatgpt_interaction "${CMAKE_CURRENT_BINARY_DIR}/chatgpt.scmod")
set_tests_properties(chatgpt-interaction PROPERTIES FIXTURES_REQUIRED chatgpt_package)

add_executable(codex_voice_control "${firmware}/packages/examples/codex_voice/control_test.cpp"
    "${components}/usb_audio/usb_audio.cpp" "${components}/mod_loader/mod_loader.cpp")
target_compile_features(codex_voice_control PRIVATE cxx_std_17)
target_include_directories(codex_voice_control PRIVATE "${firmware}/runtime"
    "${components}/mod_loader/include" "${root}/.wasm3/source" "${firmware}/abi/include" "${firmware}/core/include")
target_link_libraries(codex_voice_control PRIVATE m3)
if(MSVC)
    target_compile_options(codex_voice_control PRIVATE /UNDEBUG)
else()
    target_compile_options(codex_voice_control PRIVATE -UNDEBUG)
endif()
add_test(NAME package-codex-voice COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${firmware}/packages/examples/codex_voice/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/codex_voice.scmod")
set_tests_properties(package-codex-voice PROPERTIES FIXTURES_SETUP codex_voice_package)
add_test(NAME codex-voice-control COMMAND codex_voice_control "${CMAKE_CURRENT_BINARY_DIR}/codex_voice.scmod")
set_tests_properties(codex-voice-control PROPERTIES FIXTURES_REQUIRED codex_voice_package)
add_executable(usb_task_badge "${root}/tests/remote_dock/task_badge.cpp" "${components}/usb_audio/usb_audio.cpp")
target_compile_features(usb_task_badge PRIVATE cxx_std_17)
target_include_directories(usb_task_badge PRIVATE "${components}/expression/include" "${firmware}/runtime")
if(MSVC)
    target_compile_options(usb_task_badge PRIVATE /UNDEBUG)
else()
    target_compile_options(usb_task_badge PRIVATE -UNDEBUG)
endif()
add_test(NAME usb-task-badge COMMAND usb_task_badge "${components}/expression/task_indicator.bin")

if(HTTP_SERVICE_NODE)
    add_executable(responses_text_runner "${root}/tests/responses_text/runner.cpp" "${components}/mod_loader/mod_loader.cpp")
    target_compile_features(responses_text_runner PRIVATE cxx_std_20)
    target_include_directories(responses_text_runner PRIVATE "${components}/mod_loader/include" "${root}/.wasm3/source" "${firmware}/abi/include" "${firmware}/core/include")
    target_link_libraries(responses_text_runner PRIVATE m3)
    if(MSVC)
        target_compile_options(responses_text_runner PRIVATE /UNDEBUG)
    else()
        target_compile_options(responses_text_runner PRIVATE -UNDEBUG)
    endif()
    add_test(NAME package-responses-oracle COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${root}/tests/responses_text/guest.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/responses-oracle.scmod")
    set_tests_properties(package-responses-oracle PROPERTIES FIXTURES_SETUP responses_oracle)
    add_test(NAME responses-text-oracle COMMAND "${HTTP_SERVICE_NODE}" "${root}/tests/responses_text/oracle.mjs"
        $<TARGET_FILE:responses_text_runner> "${CMAKE_CURRENT_BINARY_DIR}/responses-oracle.scmod")
    set_tests_properties(responses-text-oracle PROPERTIES FIXTURES_REQUIRED responses_oracle)
endif()

foreach(test IN ITEMS whisper_contract agent_output_text)
    if(test STREQUAL whisper_contract)
        set(source "${firmware}/packages/probes/whisper/contract_test.cpp")
    else()
        set(source "${firmware}/packages/shared/provider_dialogues/output_text_test.cpp")
    endif()
    add_executable(${test} "${source}" "${firmware}/core/conversation/turn.cpp")
    target_compile_features(${test} PRIVATE cxx_std_17)
    target_include_directories(${test} PRIVATE "${firmware}/abi/include" "${firmware}/core/include" "${firmware}/sdk/core/include" "${firmware}/sdk/providers/include")
    if(MSVC)
        target_compile_options(${test} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${test} PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ${test} COMMAND ${test})
endforeach()
if(HTTP_SERVICE_NODE)
    add_test(NAME package-openai-cascade COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${root}/tests/installed_mod/openai_cascade_mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/openai-cascade.scmod")
    set_tests_properties(package-openai-cascade PROPERTIES FIXTURES_SETUP openai_cascade)
    add_test(NAME openai-cascade-turns COMMAND "${HTTP_SERVICE_NODE}" "${firmware}/packages/shared/provider_dialogues/openai_cascade_test.mjs"
        "${CMAKE_CURRENT_BINARY_DIR}/openai-cascade.scmod")
    set_tests_properties(openai-cascade-turns PROPERTIES FIXTURES_REQUIRED openai_cascade)
endif()

add_subdirectory("${firmware}/packages/examples/chat_audioio" chat_audioio)
add_subdirectory("${root}/tests/xiaozhi" xiaozhi)
add_subdirectory("${root}/tests/ai_stackchan" ai_stackchan)
add_subdirectory("${firmware}/packages/examples/voice_path_check/tests" voice_path_check)
if(TARGET ai_stackchan_replay)
    add_test(NAME package-minimal-voice COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
        "${firmware}/packages/examples/minimal_voice/mod.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/minimal-voice.scmod")
    set_tests_properties(package-minimal-voice PROPERTIES FIXTURES_SETUP minimal_voice_guest)
    add_test(NAME minimal-voice-wasm3 COMMAND "${AI_STACKCHAN_NODE}" "${firmware}/packages/examples/minimal_voice/test.mjs"
        "${CMAKE_CURRENT_BINARY_DIR}/minimal-voice.scmod" $<TARGET_FILE:ai_stackchan_replay>)
    set_tests_properties(minimal-voice-wasm3 PROPERTIES FIXTURES_REQUIRED minimal_voice_guest)
endif()

if(TARGET ai_stackchan_replay)
    set(monologue_dir "${firmware}/packages/examples/monologue")
    foreach(selection IN ITEMS mod ordered)
        add_test(NAME package-monologue-${selection} COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py"
            build "${monologue_dir}/${selection}.cpp" -o "${CMAKE_CURRENT_BINARY_DIR}/monologue-${selection}.scmod")
        set_tests_properties(package-monologue-${selection} PROPERTIES FIXTURES_SETUP "monologue_${selection}")
    endforeach()
    add_test(NAME monologue-all-lines-wasm3 COMMAND "${AI_STACKCHAN_NODE}" "${monologue_dir}/acceptance.mjs"
        "${CMAKE_CURRENT_BINARY_DIR}/monologue-mod.scmod" "${CMAKE_CURRENT_BINARY_DIR}/monologue-ordered.scmod"
        $<TARGET_FILE:ai_stackchan_replay>)
    set_tests_properties(monologue-all-lines-wasm3 PROPERTIES FIXTURES_REQUIRED "monologue_mod;monologue_ordered")
endif()
set(monologue_voice "${firmware}/vendor/stackchan-voice")
add_executable(monologue_reference "${firmware}/packages/examples/monologue/reference.cpp"
    "${root}/main/stackchan_dictionary.cpp" "${monologue_voice}/src/aqk2r_compat.c" "${monologue_voice}/src/aq_synth.c")
target_compile_features(monologue_reference PRIVATE cxx_std_17)
target_include_directories(monologue_reference PRIVATE "${root}/main" "${firmware}/abi/include" "${monologue_voice}/include")
target_compile_definitions(monologue_reference PRIVATE STACKCHAN_TEST_DICTIONARY="${monologue_voice}/data/stackchan-ja.aqd")
add_test(NAME monologue-reference COMMAND monologue_reference "${CMAKE_CURRENT_BINARY_DIR}/monologue-reference.tsv")

set(neck_probe "${root}/tests/mimic_pair_hil/registers")
set(scs_component "${components}/scs_servo")
add_subdirectory("${scs_component}/tests" scs-tests)
set(scs_stub "${scs_component}/tests/idf_stub")
add_executable(neck_registers_test "${neck_probe}/native_test.cpp" "${scs_stub}/fake_uart.cpp" "${scs_component}/scs_bus.cpp")
target_compile_features(neck_registers_test PRIVATE cxx_std_20)
target_include_directories(neck_registers_test PRIVATE "${scs_stub}" "${scs_component}/include" "${root}/.expected/include")
if(MSVC)
    target_compile_options(neck_registers_test PRIVATE /UNDEBUG)
else()
    target_compile_options(neck_registers_test PRIVATE -UNDEBUG)
endif()
add_test(NAME neck-registers-read-only COMMAND neck_registers_test)

add_executable(preference_receiver_test preference_receiver.cpp)
target_compile_features(preference_receiver_test PRIVATE cxx_std_17)
target_include_directories(preference_receiver_test PRIVATE "${firmware}/abi/include" "${firmware}/core/include")
if(MSVC)
    target_compile_options(preference_receiver_test PRIVATE /UNDEBUG)
else()
    target_compile_options(preference_receiver_test PRIVATE -UNDEBUG)
endif()
add_test(NAME preference-receiver COMMAND preference_receiver_test)

find_package(Threads REQUIRED)
set(lhal "${root}/LovyanHAL/src")
add_executable(lcd_transfer "${root}/tests/lcd/transfer.cpp" "${root}/main/cores3_lcd.cpp"
    "${lhal}/lovyan_hal/v2/core.cpp" "${lhal}/lovyan_hal/v2/peripherals.cpp")
target_compile_features(lcd_transfer PRIVATE cxx_std_20)
target_include_directories(lcd_transfer PRIVATE "${root}/main" "${root}/tests/stubs/esp_idf"
    "${components}/board/include" "${expression}/include")
target_include_directories(lcd_transfer SYSTEM PRIVATE "${lhal}")
target_link_libraries(lcd_transfer PRIVATE Threads::Threads)
target_compile_options(lcd_transfer PRIVATE "$<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>")
add_test(NAME lcd-transfer COMMAND lcd_transfer)
set_tests_properties(lcd-transfer PROPERTIES TIMEOUT 15)


target_link_libraries(installed_mod_test PRIVATE Threads::Threads)
file(GLOB verify_component_dirs LIST_DIRECTORIES true "${components}/*")
set(verify_component_includes)
foreach(dir IN LISTS verify_component_dirs)
    if(IS_DIRECTORY "${dir}/include")
        list(APPEND verify_component_includes "${dir}/include")
    endif()
endforeach()
list(SORT verify_component_includes)
set(verify_common_includes "${firmware}/abi/include" "${firmware}/core" "${firmware}/core/include" ${verify_component_includes})

function(add_verify_test name)
    cmake_parse_arguments(ARG "" "" "SOURCES;INCLUDES;OPTIONS" ${ARGN})
    set(target "verify_${name}")
    add_executable(${target} ${ARG_SOURCES})
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_include_directories(${target} PRIVATE ${ARG_INCLUDES} ${verify_common_includes} "${root}/tests/stubs/esp_idf")
    target_link_libraries(${target} PRIVATE Threads::Threads)
    if(MSVC)
        target_compile_options(${target} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -UNDEBUG
            "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>" ${ARG_OPTIONS})
    endif()
    add_test(NAME ${target} COMMAND ${target})
endfunction()

add_verify_test(neck_targets
    SOURCES "${firmware}/core/motion/neck_trajectory.cpp" "${firmware}/core/motion/tests/targets.cpp")
add_verify_test(sht3x
    SOURCES "${firmware}/packages/examples/unit_temperature/test.cpp")
add_verify_test(rfid_type2
    SOURCES "${firmware}/packages/examples/rfid/protocol_test.cpp")
add_verify_test(unitv2_gaze
    INCLUDES "${firmware}/sdk/core/include"
    SOURCES "${firmware}/core/motion/gaze.c" "${firmware}/packages/examples/face_tracker/tracking_test.cpp")
add_verify_test(camera_pixels
    SOURCES "${firmware}/packages/probes/camera_check/pixels_test.cpp")
add_verify_test(camera_port_capture
    INCLUDES "${root}/tests/camera_port" "${firmware}/runtime"
        "${root}/.expected/include"
    SOURCES "${root}/tests/camera_port/capture.cpp" "${root}/main/stackchan_camera.cpp"
        "${components}/board/camera_gc0308.cpp")
add_verify_test(board_peripherals
    INCLUDES "${components}/board/tests/stubs" "${root}/.expected/include"
    SOURCES "${components}/board/tests/peripherals.cpp" "${components}/board/board.cpp"
        "${components}/board/bmi270.cpp" "${components}/board/power.cpp" "${components}/board/py32.cpp"
        "${root}/main/stackchan_inputs.cpp" "${firmware}/core/input/gestures.c")
target_compile_definitions(verify_camera_port_capture PRIVATE
    CONFIG_STACKCHAN_CAMERA_ENABLED=1 CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=1)
add_verify_test(input_gestures
    SOURCES "${firmware}/core/input/gestures.c" "${firmware}/packages/probes/input_check/gestures_test.cpp")
add_verify_test(scservo_calibration_example
    INCLUDES "${firmware}/sdk/core/include"
    OPTIONS -Wno-attributes -Wno-missing-field-initializers
    SOURCES "${firmware}/packages/examples/calibration/test.cpp" "${firmware}/packages/examples/calibration/mod.cpp"
        "${components}/robot_io/servo_drivers.cpp" "${firmware}/core/motion/neck_trajectory.cpp")
add_verify_test(http_server_listeners
    INCLUDES "${root}/tests/http_server/ports" "${firmware}/sdk/core/include" "${firmware}/sdk/providers/include"
    OPTIONS -Wno-attributes -Wno-missing-field-initializers
    SOURCES "${root}/tests/http_server/service.cpp" "${root}/main/stackchan_mod_server.cpp")
add_verify_test(http_server_mailbox
    SOURCES "${root}/tests/server_mailbox.cpp")
add_verify_test(websocket_messages
    SOURCES "${root}/tests/websocket_messages.cpp")
add_verify_test(websocket_worker_fifo
    SOURCES "${root}/tests/websocket_fifo.cpp")
add_verify_test(external_servos
    SOURCES "${components}/robot_io/servo_packets.cpp" "${components}/robot_io/servo_drivers.cpp"
        "${components}/robot_io/tests/external.cpp" "${firmware}/core/motion/neck_trajectory.cpp")
add_verify_test(robot_geometry
    SOURCES "${components}/robot_io/tests/conversions.cpp")
add_verify_test(base_servo_calibration
    INCLUDES "${components}/robot_io/tests/nvs_stub"
    SOURCES "${components}/robot_io/base_servo_settings.cpp" "${components}/robot_io/base_servo_nvs.cpp"
        "${components}/robot_io/tests/calibration.cpp")
add_verify_test(render_during_mod
    SOURCES "${components}/mod_host/tests/render_during_mod.cpp")
add_verify_test(pcm_streaming
    SOURCES "${components}/voice/tests/playback.cpp")
add_verify_test(voice
    SOURCES "${components}/voice/voice.cpp" "${components}/voice/tests/voice.cpp")

add_test(NAME layout-invariants COMMAND "${Python3_EXECUTABLE}" "${root}/tools/check_layout.py")

set(ai_client "${firmware}/packages/examples/stackchan_ai_client")
set(ai_client_package "${CMAKE_CURRENT_BINARY_DIR}/stackchan-ai-client.scmod")
add_executable(registration_qr_test "${ai_client}/tests/registration_qr.cpp" "${components}/mod_loader/mod_loader.cpp")
target_compile_features(registration_qr_test PRIVATE cxx_std_20)
target_include_directories(registration_qr_test PRIVATE "${components}/mod_loader/include" "${firmware}/abi/include" "${firmware}/sdk/core/include" "${root}/.wasm3/source")
target_link_libraries(registration_qr_test PRIVATE m3)
add_test(NAME package-stackchan-ai-client COMMAND "${Python3_EXECUTABLE}" "${root}/tools/mod.py" build
    "${ai_client}/mod.cpp" "${ai_client}/transport.cpp" -o "${ai_client_package}")
set_tests_properties(package-stackchan-ai-client PROPERTIES FIXTURES_SETUP ai_client_guest)
add_test(NAME registration-qr COMMAND registration_qr_test "${ai_client_package}")
set_tests_properties(registration-qr PROPERTIES FIXTURES_REQUIRED ai_client_guest)

if(UNIX AND HTTP_SERVICE_NODE)
    add_executable(ai_client_wasm3 "${ai_client}/tests/wasm3_bridge.cpp" "${components}/mod_loader/mod_loader.cpp")
    target_compile_features(ai_client_wasm3 PRIVATE cxx_std_20)
    target_include_directories(ai_client_wasm3 PRIVATE "${firmware}/runtime" "${firmware}/core/include" "${components}/mod_loader/include" "${firmware}/abi/include" "${firmware}/sdk/core/include" "${root}/.wasm3/source")
    target_link_libraries(ai_client_wasm3 PRIVATE m3)
    add_test(NAME ai-client-wasm3 COMMAND "${Python3_EXECUTABLE}" "${ai_client}/tests/wasm3_bridge.py"
        $<TARGET_FILE:ai_client_wasm3> "${HTTP_SERVICE_NODE}" "${ai_client_package}")
    set_tests_properties(ai-client-wasm3 PROPERTIES FIXTURES_REQUIRED ai_client_guest TIMEOUT 90)
endif()
