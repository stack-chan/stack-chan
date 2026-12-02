cmake_minimum_required(VERSION 3.22)
project(mod_loader_tests LANGUAGES C CXX)
set(loader "${CMAKE_CURRENT_LIST_DIR}/..")
set(root "${loader}/../..")
set(firmware "${root}/../..")
set(m3 "${root}/.wasm3/source")
add_subdirectory("${m3}" wasm3)
find_package(ZLIB REQUIRED)
add_executable(test_loader test_loader.cpp slots.cpp "${loader}/mod_loader.cpp"
    "${firmware}/core/mod/package.cpp" "${firmware}/runtime/mod_slots.cpp"
    "${root}/target/mod_partitions.cpp")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(test_loader PRIVATE sd_menu.cpp "${root}/target/sd_mod_manager.cpp"
        "${root}/target/stackchan_sd_card.cpp")
    target_compile_definitions(test_loader PRIVATE TEST_SD_MENU=1)
endif()
target_compile_features(test_loader PRIVATE cxx_std_17)
target_include_directories(test_loader PRIVATE "${root}/tests/stubs/esp_idf" "${loader}/include" "${firmware}/abi/include" "${firmware}/sdk/core/include")
target_link_libraries(test_loader PRIVATE m3 m ZLIB::ZLIB)
