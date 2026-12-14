#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>
#include "esp_err.h"

typedef struct {
    int64_t timestamp_ms;
    int emg_bicep;          // emg1: crudo ADC 12-bit (0 - 4095)
    int emg_tricep;         // emg2: crudo ADC 12-bit (0 - 4095)
} sensor_frame_t;

esp_err_t sensors_init(void);

// Lee los 2 canales EMG (promedio de EMG_OVERSAMPLE lecturas por canal).
// No toca frame->timestamp_ms: lo asigna quien llama.
esp_err_t sensors_read(sensor_frame_t *out);

#endif // SENSORS_H
