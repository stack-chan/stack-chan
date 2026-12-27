idf_component_register(SRCS "voice.cpp" "cores3_audio.cpp" "cores3_playback.cpp" "cores3_stream.cpp"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "internal" "../../../../core/include"
                       PRIV_REQUIRES board LovyanHAL esp_timer freertos nvs_flash)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
