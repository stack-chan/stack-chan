idf_component_register(SRCS "live_peer.cpp" "live_signaling.cpp" "live_https.cpp" "live_conversation.cpp" "live_opus.cpp"
    INCLUDE_DIRS "include" "../../../../abi/include"
    PRIV_INCLUDE_DIRS "../voice/internal"
    REQUIRES esp_peer espressif__cjson esp_http_client mbedtls
    PRIV_REQUIRES voice LovyanHAL esp_wifi nvs_flash esp_timer)
target_sources(${COMPONENT_LIB} PRIVATE live_duplex.cpp live_host.cpp)
if(STACKCHAN_LIVE_FIXTURE_URL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STACKCHAN_LIVE_FIXTURE_URL="${STACKCHAN_LIVE_FIXTURE_URL}")
endif()
target_compile_definitions(${COMPONENT_LIB} INTERFACE STACKCHAN_HAS_LIVE_PEER=1)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
