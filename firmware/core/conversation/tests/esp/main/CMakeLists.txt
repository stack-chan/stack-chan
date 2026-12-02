idf_component_register(SRCS "app.c" "../../../turn.cpp" "../../turn_test.c" INCLUDE_DIRS ".")
set_source_files_properties("../../turn_test.c" PROPERTIES COMPILE_DEFINITIONS "main=sc_turn_test")
target_compile_options(${COMPONENT_LIB} PRIVATE -UNDEBUG)
