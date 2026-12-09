#ifndef SENSORS_H
#define SENSORS_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    float ax, ay, az;   // Aceleracion [g]
    float gx, gy, gz;   // Velocidad angular [deg/s]
    float pitch;        // Inclinacion estimada [deg]
    float roll;         // Alabeo estimado [deg]
    bool valid;         // true si la IMU respondio correctamente
} imu_data_t;

typedef struct {
    int64_t timestamp_ms;
    int emg_bicep;          // Crudo ADC 12-bit (0 - 4095)
    int emg_tricep;         // Crudo ADC 12-bit (0 - 4095)
    imu_data_t imu_back;    // Referencia tronco (0x68)
    imu_data_t imu_bicep;   // Brazo (0x69)
    float rel_pitch;        // Angulo relativo brazo vs espalda (elevacion) [deg]
    float rel_roll;         // Angulo relativo lateral [deg]
} sensor_frame_t;

esp_err_t sensors_init(void);
void sensors_read(sensor_frame_t *out, float dt_sec);

#endif // SENSORS_H
