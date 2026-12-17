idf_component_register(
    SRCS "main.c" "sensors.c" "intent.c" "actuators.c" "telemetry.c" "calibracion.c"
    INCLUDE_DIRS "."
    REQUIRES esp_adc esp_timer driver ei_model
)
