get_filename_component(component_dir "${CMAKE_CURRENT_LIST_DIR}" REALPATH)
get_filename_component(core "${component_dir}/.." REALPATH)
idf_component_register(SRCS "${core}/local_tts.cpp" "${core}/local_tts_stream.cpp" "${core}/local_tts_esp.cpp"
    "${core}/local_tts_models.cpp" "${core}/local_speech_host.cpp"
    INCLUDE_DIRS "${core}" "${core}/../../abi/include"
    REQUIRES kome-tts-esp32 mame-tts-esp32 esp_timer heap freertos)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

if(STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS)
endif()
