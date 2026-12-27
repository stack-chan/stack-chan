idf_component_register(SRCS "robot_io.cpp" "servo_drivers.cpp" "servo_packets.cpp" "servo_config.cpp" "base_servo_settings.cpp" "base_servo_nvs.cpp" "external_servos.cpp" INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "../../../../core/include" PRIV_REQUIRES board scs_servo esp_driver_ledc esp_timer nvs_flash)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
target_sources(${COMPONENT_LIB} PRIVATE "../../../../core/motion/neck_trajectory.cpp")
