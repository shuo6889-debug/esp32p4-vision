idf_component_register(SRCS "main.c" "screen.c" "ui.c" "settings.c" "preferences.c" "panel.c" "touch.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES ek_bus ek_core ek_net ek_storage robot_ai robot_cam robot_audio
        esp_lcd esp_hal_lcd esp_hw_support esp_driver_i2c esp_timer nvs_flash esp_psram heap
    EMBED_FILES "glyphs.bin")
