idf_component_register(SRCS "voice.cpp" "cores3_audio.cpp" "cores3_playback.cpp" INCLUDE_DIRS "include"
                       PRIV_REQUIRES M5Unified esp_timer freertos)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
