file(GLOB_RECURSE EI_SOURCES
    "edge-impulse-sdk/*.c"
    "edge-impulse-sdk/*.cc"
    "edge-impulse-sdk/*.cpp"
    "edge-impulse-sdk/*.S"
    "tflite-model/*.c"
    "tflite-model/*.cc"
    "tflite-model/*.cpp"
)

# Busca todas las subcarpetas 'include' dentro del esp-dsp empaquetado por Edge Impulse
file(GLOB ESP_DSP_INC_DIRS
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    "edge-impulse-sdk/porting/espressif/esp-dsp/modules/*/include"
)

idf_component_register(
    SRCS "classifier.cpp" ${EI_SOURCES}
    INCLUDE_DIRS
        "."
        "edge-impulse-sdk"
        "model-parameters"
        "tflite-model"
        "edge-impulse-sdk/porting/espressif/esp-dsp"
        ${ESP_DSP_INC_DIRS}
    PRIV_REQUIRES
        esp_timer
        esp_psram
)

# Edge Impulse usa macros estándar y CMSIS; definimos esto para evitar conflictos en ESP32-S3
target_compile_definitions(${COMPONENT_LIB} PUBLIC
    EI_CLASSIFIER_USE_FULL_TFLITE=0
    EIDSP_QUANTIZE_FILTERBANK=0
)

# Silencia warnings internos del SDK de terceros para tener una compilación limpia
target_compile_options(${COMPONENT_LIB} PRIVATE -w)
