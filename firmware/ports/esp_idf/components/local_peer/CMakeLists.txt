idf_component_register(SRCS "../../../../runtime/local_peer/peer.cpp" "../../../../runtime/local_peer/ble_record.cpp" INCLUDE_DIRS "../../../../runtime" "../../../../abi/include" REQUIRES espressif__cjson)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
