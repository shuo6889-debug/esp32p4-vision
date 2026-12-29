idf_component_register(
    SRCS "robot_cam.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c
    PRIV_REQUIRES esp_cam_sensor esp_sccb_intf esp_driver_cam esp_driver_isp esp_driver_jpeg esp_mm
)
