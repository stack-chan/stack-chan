idf_component_register(SRCS usb_audio.cpp INCLUDE_DIRS "../../../../runtime")
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
