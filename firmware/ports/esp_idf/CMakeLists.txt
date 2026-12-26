cmake_minimum_required(VERSION 3.22)

if(NOT DEFINED SDKCONFIG_DEFAULTS AND NOT DEFINED ENV{SDKCONFIG_DEFAULTS})
    set(SDKCONFIG_DEFAULTS sdkconfig.defaults sdkconfig.beacon.defaults)
elseif(NOT DEFINED SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "$ENV{SDKCONFIG_DEFAULTS}")
endif()

set(IDF_TARGET esp32s3 CACHE STRING "M5Stack CoreS3 target")
if(NOT IDF_TARGET STREQUAL "esp32s3")
    message(FATAL_ERROR "The CoreS3 host requires IDF_TARGET=esp32s3")
endif()
set(base "${CMAKE_CURRENT_SOURCE_DIR}/.upstream")
if(NOT EXISTS "${base}/components/M5Unified/src/M5Unified.h")
    message(FATAL_ERROR "Run python prepare.py from firmware/ports/esp_idf before configuring")
endif()
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/LovyanHAL"
    "${base}/components/M5Unified"
    "${base}/components/tl_expected"
    "${base}/components/board"
    "${base}/components/scs_servo"
    "${base}/components/jtts"
    "${base}/components/hts_engine"
    "${base}/components/saanotts")
option(STACKCHAN_ENABLE_WEBRTC "Enable ESP WebRTC live_peer support" ON)
option(STACKCHAN_ENABLE_WAKENET "Enable WakeNet wakeword detector" ON)
if(STACKCHAN_ENABLE_WEBRTC)
    set(STACKCHAN_WEBRTC_SOLUTION "${CMAKE_CURRENT_SOURCE_DIR}/.webrtc" CACHE PATH "Checkout of the pinned Espressif WebRTC solution")
    if(NOT STACKCHAN_WEBRTC_SOLUTION)
        set(STACKCHAN_WEBRTC_SOLUTION "${CMAKE_CURRENT_SOURCE_DIR}/.webrtc")
    endif()
    if(NOT EXISTS "${STACKCHAN_WEBRTC_SOLUTION}/components/esp_peer/CMakeLists.txt")
        message(FATAL_ERROR "Run python prepare.py in firmware/ports/esp_idf to install the pinned ESP WebRTC peer")
    endif()
    list(APPEND EXTRA_COMPONENT_DIRS "${STACKCHAN_WEBRTC_SOLUTION}/components/esp_peer")
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_SOURCE_DIR}/components/live_peer/sdkconfig.defaults")
else()
    list(APPEND EXCLUDE_COMPONENTS live_peer)
endif()
if(NOT STACKCHAN_ENABLE_WAKENET)
    list(APPEND EXCLUDE_COMPONENTS stackchan_wakenet)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(stack-chan-host)
esptool_py_flash_to_partition(flash voice_dict "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/stackchan-voice/data/stackchan-ja.aqd")
