cmake_minimum_required(VERSION 3.22)
project(stackchan_formant_test LANGUAGES C CXX)
set(idf_project "${CMAKE_CURRENT_LIST_DIR}/../../..")
add_subdirectory("${idf_project}/.upstream/components/jtts/test/host" jtts-host EXCLUDE_FROM_ALL)
if(MINGW)
    # This host lacks C11 aligned_alloc. Disable the optional Sano backend
    # exactly as in the CoreS3 configuration, leaving the formant engine intact.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/sdkconfig.h" "")
    set_source_files_properties("${idf_project}/.upstream/components/jtts/src/sano_synth.cpp"
        TARGET_DIRECTORY jtts PROPERTIES COMPILE_DEFINITIONS ESP_PLATFORM
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
endif()
add_executable(formant_test formant.cpp ../formant_tts.cpp ../../voice/voice.cpp)
target_compile_features(formant_test PRIVATE cxx_std_20)
target_include_directories(formant_test PRIVATE ../include ../../voice/include)
target_link_libraries(formant_test PRIVATE jtts)
if(MSVC)
    target_compile_options(formant_test PRIVATE /UNDEBUG)
else()
    target_compile_options(formant_test PRIVATE -UNDEBUG)
endif()
enable_testing()
add_test(NAME formant-pcm COMMAND formant_test)
