idf_component_register(
    SRCS "board.cpp" "cores3.cpp" "bmi270.cpp" "power.cpp" "py32.cpp" "camera_gc0308.cpp"
    INCLUDE_DIRS "include"
    REQUIRES LovyanHAL tl_expected esp_driver_gpio esp_driver_uart
    PRIV_REQUIRES esp_driver_i2c esp_psram espressif__esp32-camera
)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
