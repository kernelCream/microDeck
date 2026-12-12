idf_component_register(SRCS "compat.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_uart esp_driver_gpio esp_driver_usb_serial_jtag esp_driver_tsens esp_wifi esp_netif
                                esp_event nvs_flash esp_timer esp_psram spi_flash app_update bootloader_support esp_hw_support)
