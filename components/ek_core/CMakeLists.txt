idf_component_register(
    SRCS "ek_button.c" "ek_gptimer.c" "ek_rtos.c" "ek_sleep.c" "ek_system.c" "ek_timer.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer esp_hw_support esp_system freertos esp_driver_gptimer
    PRIV_REQUIRES heap
)
