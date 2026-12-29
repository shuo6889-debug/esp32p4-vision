idf_component_register(
    SRCS "robot_audio.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c
    PRIV_REQUIRES ek_bus esp_driver_gpio esp_driver_i2s esp_codec_dev
)
