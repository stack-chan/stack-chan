idf_component_register(SRCS "../../../../runtime/dnssd/service.cpp" "../../target/mdns_socket.cpp" INCLUDE_DIRS "../../../../runtime" "../../../../abi/include" REQUIRES lwip)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
