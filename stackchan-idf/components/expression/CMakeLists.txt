set(avds "${CMAKE_CURRENT_LIST_DIR}/../../../core/expression/avds")
idf_component_register(SRCS "expression.cpp" "avatar.cpp" "image_avatar.cpp" "${avds}/avds-engine.c" "${avds}/avds-render.c" "face_design.cpp" "drawer_model.cpp" "localization.cpp" "mini_canvas.cpp" INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "${avds}" EMBED_FILES "sprites.bin" "face_masks.bin" "drawer_font.bin")
target_sources(${COMPONENT_LIB} PRIVATE balloon.cpp)
target_add_binary_data(${COMPONENT_LIB} "balloon.bin" BINARY)
