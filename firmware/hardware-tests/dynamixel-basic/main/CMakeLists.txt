idf_component_register(SRCS "main.c" "dxl_proto.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_uart esp_driver_gpio)
