set(formant_sources
    src/jtts.cpp
    src/kana_table.cpp
    src/phoneme.cpp
    src/prosody.cpp
    src/formant_tables.cpp
    src/formant_synth.cpp)

if(COMMAND idf_component_register)
    idf_component_register(SRCS ${formant_sources} INCLUDE_DIRS "include")
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
else()
    add_library(jtts STATIC ${formant_sources})
    target_include_directories(jtts PUBLIC include)
    target_compile_features(jtts PUBLIC cxx_std_20)
endif()
