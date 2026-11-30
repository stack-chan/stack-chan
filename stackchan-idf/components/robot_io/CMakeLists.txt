idf_component_register(SRCS "robot_io.cpp" INCLUDE_DIRS "include" PRIV_REQUIRES board scs_servo driver esp_timer)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
