idf_component_register(SRCS "../../../host/runtime/dnssd/service.cpp" "../../../host/targets/esp_idf/mdns_socket.cpp" INCLUDE_DIRS "../../../host/runtime" "../../../abi/include" REQUIRES lwip)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
