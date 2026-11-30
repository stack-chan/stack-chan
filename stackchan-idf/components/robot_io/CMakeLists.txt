idf_component_register(SRCS "robot_io.cpp" "servo_drivers.cpp" "servo_packets.cpp" "servo_config.cpp" "external_servos.cpp" INCLUDE_DIRS "include" PRIV_REQUIRES board scs_servo driver esp_timer nvs_flash)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
target_sources(${COMPONENT_LIB} PRIVATE "../../../core/motion/neck_trajectory.cpp")
