idf_component_register(SRCS "cartstore.cpp" INCLUDE_DIRS "."
                       REQUIRES gblink spi_flash esp_partition app_update nvs_flash)
