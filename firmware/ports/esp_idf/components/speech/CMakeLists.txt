idf_component_register(SRCS "formant_tts.cpp" INCLUDE_DIRS "include"
    REQUIRES voice PRIV_REQUIRES jtts)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
