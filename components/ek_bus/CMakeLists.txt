idf_component_register(
    SRCS "ek_i2c.c" "ek_spi.c" "ek_uart.c" "ek_i2s.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c esp_driver_spi esp_driver_uart esp_driver_i2s esp_hal_gpio
)
