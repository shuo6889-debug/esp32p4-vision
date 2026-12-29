set(ek_local_deps "")
if(IDF_TARGET STREQUAL "esp32p4" AND "$ENV{IDF_COMPONENT_MANAGER}" STREQUAL "0")
    list(APPEND ek_local_deps esp_hosted)
endif()
idf_component_register(
    SRCS "ek_wifi.c" "ek_http.c" "ek_sntp.c" "ek_udp.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_netif esp_wifi
    PRIV_REQUIRES nvs_flash esp_event esp_http_client mbedtls lwip ${ek_local_deps}
)
