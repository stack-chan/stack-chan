idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "../../../../../main" REQUIRES nvs_flash esp_timer hal)
target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_STACKCHAN_WIFI_SSID="")
