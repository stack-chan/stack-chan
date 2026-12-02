idf_component_register(SRCS "../../../host/runtime/local_peer/peer.cpp" "../../../host/runtime/local_peer/ble_record.cpp" INCLUDE_DIRS "../../../host/runtime" "../../../abi/include" REQUIRES json)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
