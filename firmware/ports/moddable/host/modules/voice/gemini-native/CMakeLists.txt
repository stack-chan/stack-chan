idf_component_register(
  SRCS "gemini-native-http.c"
  PRIV_REQUIRES esp_http_client esp-tls esp_timer mbedtls
)
