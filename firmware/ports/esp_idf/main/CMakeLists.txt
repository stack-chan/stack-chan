idf_component_register(SRCS stackchan_mod_server.cpp stackchan_timelines.cpp stackchan_widgets.cpp "stackchan_dictionary.cpp" "../../../vendor/stackchan-voice/src/aqk2r_compat.c" "../../../vendor/stackchan-voice/src/aq_synth.c" "../../../core/input/gestures.c" "../../../core/motion/gaze.c" "../../../core/scene/scene.c" stackchan_inputs.cpp stackchan_camera.cpp app_main.cpp stackchan_preferences.cpp stackchan_mod.cpp stackchan_mod_network.cpp stackchan_mod_http.cpp
    INCLUDE_DIRS "." "../../../abi/include" "../../../core" "../../../core/include" "../.dr_libs" "../../../vendor/stackchan-voice/include" PRIV_REQUIRES LovyanHAL esp_driver_spi esp_driver_gpio REQUIRES esp_http_server dnssd local_peer usb_audio esp_driver_usb_serial_jtag esp_partition espressif__esp32-camera mod_loader esp_http_client mbedtls board mod_host voice expression nvs_flash esp_wifi esp_netif esp_event esp_timer lwip)
target_sources(${COMPONENT_LIB} PRIVATE "../target/thumbnail.cpp" "../target/stackchan_artwork.cpp" "../target/stackchan_units.cpp" "../target/stackchan_usb_dock.cpp")
set(launcher "${CMAKE_CURRENT_LIST_DIR}/../../../runtime/host_launcher.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "${launcher}")
set_source_files_properties("${launcher}" PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/../../../sdk/core/include"
    COMPILE_OPTIONS "-Wno-attributes")
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_websocket.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_nus.cpp" "../target/stackchan_stk_ble.cpp" "../target/stackchan_peer_ble.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_preference_ble.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_ble.cpp" "../target/stackchan_beacon.cpp")
idf_component_optional_requires(PRIVATE bt)
idf_component_optional_requires(PRIVATE live_peer stackchan_wakenet)
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_rfid.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../target/stackchan_sd_card.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../target/sd_mod_manager.cpp")
idf_component_optional_requires(PRIVATE fatfs esp_driver_sdspi)
target_sources(${COMPONENT_LIB} PRIVATE "../../../runtime/gaze_tracking.cpp" "../../../runtime/installed_mod.cpp" "../../../runtime/audio_channels.cpp" "../../../runtime/installed_scene.cpp" "../../../runtime/stackchan_mp3.cpp" "../target/mod_platform.cpp" "../target/stackchan_peer.cpp" "../target/stackchan_dnssd.cpp")

target_sources(${COMPONENT_LIB} PRIVATE avatar3d.cpp cores3_lcd.cpp)

set_property(SOURCE cores3_lcd.cpp avatar3d.cpp stackchan_mod.cpp APPEND PROPERTY COMPILE_OPTIONS -O3)

idf_component_optional_requires(PRIVATE stackchan_local_tts)
if(DEFINED STACKCHAN_ENABLE_LOCAL_TTS AND STACKCHAN_ENABLE_LOCAL_TTS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STACKCHAN_HAS_LOCAL_TTS)
    target_sources(${COMPONENT_LIB} PRIVATE "../target/local_tts_sd_models.cpp" "../target/local_speech_host.cpp")
endif()
