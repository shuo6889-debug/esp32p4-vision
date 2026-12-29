idf_component_register(
    SRCS "robot_ai.c" "ai_http.c" "ai_audio.c" "ai_protocol.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_http_client mbedtls cjson esp_timer esp_hw_support heap log
)
