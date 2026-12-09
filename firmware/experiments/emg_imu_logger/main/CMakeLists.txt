idf_component_register(SRCS "emg.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_i2c esp_adc esp_timer)
