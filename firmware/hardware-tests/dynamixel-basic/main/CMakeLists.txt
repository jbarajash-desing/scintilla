# Elegir UNA aplicacion: main | mario_bros | gravity | scan_baud | set_baud
set(APP mario_bros)

idf_component_register(SRCS "${APP}.c" "dxl_proto.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_uart esp_driver_gpio)
