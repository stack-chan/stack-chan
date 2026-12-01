if(NOT STACKCHAN_ENABLE_WAKENET)
    idf_component_register()
    return()
endif()
idf_component_register(SRCS "detector.c" PRIV_INCLUDE_DIRS "../../../abi/include" PRIV_REQUIRES espressif__esp-sr esp_rom heap)
idf_component_get_property(vendor espressif__esp-sr COMPONENT_DIR)
find_program(STACKCHAN_NODE node REQUIRED)
set(output "${CMAKE_CURRENT_BINARY_DIR}/assets")
set(model "${output}/stackchan-wakenet-v247.bin")
set(notice "${output}/esp-sr-2.4.7-LICENSE.txt")
set(coefficients "${vendor}/model/wakenet_model/wn9l_histackchan_tts3")
add_custom_command(OUTPUT "${model}" "${notice}"
    COMMAND "${STACKCHAN_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/package-model.mjs" "${vendor}" "${output}"
    DEPENDS package-model.mjs "${vendor}/idf_component.yml" "${vendor}/LICENSE"
        "${coefficients}/wn9_index" "${coefficients}/wn9_data" "${coefficients}/_MODEL_INFO_"
    VERBATIM)
configure_file(model.S.in "${CMAKE_CURRENT_BINARY_DIR}/wake_model.S" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/wake_model.S" PROPERTIES OBJECT_DEPENDS "${model}")
target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/wake_model.S")
target_add_binary_data(${COMPONENT_LIB} "${notice}" TEXT RENAME_TO wake_notice)
target_compile_definitions(${COMPONENT_LIB} INTERFACE STACKCHAN_HAS_WAKENET=1)
