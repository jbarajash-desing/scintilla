#pragma once
// XIAO ESP32-S3. Confirmar con el esquematico.
#define PIN_I2C_SDA      5    // D4
#define PIN_I2C_SCL      6    // D5
#define PIN_EMG_BICEPS   1    // D0, ADC1_CH0
#define PIN_EMG_TRICEPS  2    // D1, ADC1_CH1
#define PIN_DXL_DIR      3    // D2, reservado (si la interfaz lo necesita)
#define PIN_DXL_TX       43   // D6
#define PIN_DXL_RX       44   // D7

#define IMU_ADDR_ESPALDA 0x68  // AD0 a GND
#define IMU_ADDR_BICEPS  0x69  // AD0 a 3V3
