idf_component_register(
    SRCS "ek_nvs.c" "ek_spiffs.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash
    PRIV_REQUIRES spiffs vfs
)
