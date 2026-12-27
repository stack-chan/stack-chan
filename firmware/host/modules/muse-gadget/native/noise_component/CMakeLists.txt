idf_build_get_property(project_dir PROJECT_DIR)
include("${project_dir}/muse-sdk.cmake")
set(NOISE_ROOT "${MUSE_SDK}/components/noise_core")
idf_component_register(SRCS "noise_api.cpp" "${MUSE_SDK}/components/muse/muse_voice_call_core.c"
  "${NOISE_ROOT}/src/ClientSession.cpp" "${NOISE_ROOT}/src/InitiatorHandshake.cpp"
  "${NOISE_ROOT}/src/PsaCryptoBackend.cpp" "${NOISE_ROOT}/src/ServiceCodec.cpp"
  "${NOISE_ROOT}/src/Status.cpp" "${NOISE_ROOT}/src/Transport.cpp" "${NOISE_ROOT}/src/TransportFrameCodec.cpp"
  INCLUDE_DIRS ".." "${NOISE_ROOT}/include" PRIV_REQUIRES mbedtls secure_random esp_timer)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
target_compile_options(${COMPONENT_LIB} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-std=c++17;-fno-exceptions;-fno-rtti>")
