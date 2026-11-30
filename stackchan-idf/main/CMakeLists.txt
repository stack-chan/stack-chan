set(STACKCHAN_MOD_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../mods/hand_props/mod.cpp"
    CACHE FILEPATH "C++ MOD entry point")
idf_component_register(SRCS gaze_tracking.cpp stackchan_units.cpp stackchan_usb_dock.cpp stackchan_mp3.cpp "stackchan_dictionary.cpp" "../../firmware/vendor/stackchan-voice/src/aqk2r_compat.c" "../../firmware/vendor/stackchan-voice/src/aq_synth.c" stackchan_inputs.cpp stackchan_camera.cpp app_main.cpp stackchan_preferences.cpp stackchan_mod.cpp stackchan_mod_network.cpp stackchan_mod_installed.cpp stackchan_mod_http.cpp "../.upstream/main/battery.cpp" "${STACKCHAN_MOD_SOURCE}"
    INCLUDE_DIRS "." "../.dr_libs" "../../firmware/vendor/stackchan-voice/include" REQUIRES usb_audio esp_driver_usb_serial_jtag esp_partition espressif__esp32-camera mod_loader esp_http_client mbedtls board mod_host voice expression nvs_flash esp_wifi esp_netif esp_event esp_timer lwip)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
