#pragma once
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32S3   // PROVISIONAL: confirmar con el esquematico
#define PIN_SDA   8
#define PIN_SCL   9
#define EMG1_CH   ADC_CHANNEL_0   // GPIO1
#define EMG2_CH   ADC_CHANNEL_1   // GPIO2
#else                           // ESP32-C3 (prototipo actual)
#define PIN_SDA   6
#define PIN_SCL   7
#define EMG1_CH   ADC_CHANNEL_0   // GPIO0
#define EMG2_CH   ADC_CHANNEL_1   // GPIO1
#endif
