#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"

// Bus I2C nativo en Seeed Studio XIAO ESP32-S3 (D4 = SDA, D5 = SCL)
#define PIN_I2C_SDA         GPIO_NUM_5
#define PIN_I2C_SCL         GPIO_NUM_6
#define I2C_FREQ_HZ         400000

// Direcciones MPU6050
#define IMU_ADDR_BACK       0x68  // Pin AD0 a GND (Espalda / Tronco)
#define IMU_ADDR_BICEP      0x69  // Pin AD0 a 3.3V (Biceps / Munon)

// Canales ADC1 en XIAO ESP32-S3 (A0 = GPIO1, A1 = GPIO2)
#define EMG_BICEP_CH        ADC_CHANNEL_0
#define EMG_TRICEP_CH       ADC_CHANNEL_1

#endif // BOARD_PINS_H
