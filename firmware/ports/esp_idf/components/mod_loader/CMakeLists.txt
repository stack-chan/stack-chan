set(m3 "${CMAKE_CURRENT_LIST_DIR}/../../.wasm3/source")
set(sources m3_bind m3_code m3_compile m3_core m3_deterministic m3_env m3_exec
    m3_function m3_info m3_module m3_parse m3_snapshot m3_validate m3_xxh64)
list(TRANSFORM sources PREPEND "${m3}/")
list(TRANSFORM sources APPEND ".c")
set(common "${CMAKE_CURRENT_LIST_DIR}/../../../..")
set(esp_idf "${CMAKE_CURRENT_LIST_DIR}/../..")
idf_component_register(SRCS "mod_loader.cpp" "${common}/core/mod/package.cpp"
    "${common}/runtime/mod_slots.cpp" "${esp_idf}/target/mod_partitions.cpp" ${sources}
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "${m3}" PRIV_REQUIRES esp_partition)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ESP32=1 M3_IN_IRAM=1
    d_m3UseDispatchLoop=1 d_m3HasGasMetering=1 d_m3MaxLinearMemoryPages=8 d_m3MaxNativeStack=16384)
set_source_files_properties(${sources} PROPERTIES COMPILE_OPTIONS "-O2;-foptimize-sibling-calls;-Wno-error")
