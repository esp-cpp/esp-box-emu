idf_component_register(SRCS "updater.cpp" "screen.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES app_update esp_hal_usb esp_timer hal driver esp_driver_gpio esp_driver_i2c
                                esp_driver_spi esp_lcd ota dispatcher system usb_device)
