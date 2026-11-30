idf_component_register(SRCS stackchan_mod_server.cpp stackchan_timelines.cpp stackchan_widgets.cpp gaze_tracking.cpp stackchan_units.cpp stackchan_usb_dock.cpp stackchan_mp3.cpp "stackchan_dictionary.cpp" "../../firmware/vendor/stackchan-voice/src/aqk2r_compat.c" "../../firmware/vendor/stackchan-voice/src/aq_synth.c" stackchan_inputs.cpp stackchan_camera.cpp app_main.cpp stackchan_preferences.cpp stackchan_mod.cpp stackchan_mod_network.cpp stackchan_mod_installed.cpp stackchan_mod_http.cpp "../.upstream/main/battery.cpp"
    INCLUDE_DIRS "." "../.dr_libs" "../../firmware/vendor/stackchan-voice/include" REQUIRES esp_http_server dnssd local_peer usb_audio esp_driver_usb_serial_jtag esp_partition espressif__esp32-camera mod_loader esp_http_client mbedtls board mod_host voice expression nvs_flash esp_wifi esp_netif esp_event esp_timer lwip)
target_sources(${COMPONENT_LIB} PRIVATE thumbnail.cpp stackchan_artwork.cpp)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
target_sources(${COMPONENT_LIB} PRIVATE "../../host/targets/esp_idf/stackchan_websocket.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../../host/targets/esp_idf/stackchan_ble.cpp" "../../host/targets/esp_idf/stackchan_beacon.cpp")
idf_component_optional_requires(PRIVATE bt)
target_sources(${COMPONENT_LIB} PRIVATE "../../host/targets/esp_idf/stackchan_rfid.cpp")
target_sources(${COMPONENT_LIB} PRIVATE "../../host/runtime/installed_mod.cpp" "../../host/targets/esp_idf/mod_platform.cpp" "../../host/targets/esp_idf/stackchan_peer.cpp" "../../host/targets/esp_idf/stackchan_dnssd.cpp")
