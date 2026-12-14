#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "esp_adc/adc_oneshot.h"

// Canales ADC1 en XIAO ESP32-S3 (A0 = GPIO1 = ADC1_CH0, A1 = GPIO2 = ADC1_CH1)
// ADC1 (no ADC2) para no tener conflictos si algun dia se usa WiFi/BLE.
#define EMG_BICEP_CH        ADC_CHANNEL_1   // emg1 = bíceps, en A1 (GPIO2)
#define EMG_TRICEP_CH       ADC_CHANNEL_0   // emg2 = tríceps, en A0 (GPIO1)

#endif // BOARD_PINS_H
