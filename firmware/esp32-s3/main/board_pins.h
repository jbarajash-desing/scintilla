#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "driver/uart.h"

// Canales ADC1 en XIAO ESP32-S3 (A0 = GPIO1 = ADC1_CH0, A1 = GPIO2 = ADC1_CH1)
#define EMG_BICEP_CH        ADC_CHANNEL_1   // emg1 = bíceps, en A1 (GPIO2)
#define EMG_TRICEP_CH       ADC_CHANNEL_0   // emg2 = tríceps, en A0 (GPIO1)

// Entrada digital para cambiar de articulacion (D4 = GPIO5, pull-down interno)
#define PIN_JOINT_SELECT    GPIO_NUM_5

// Bus Dynamixel AX-12A en XIAO ESP32-S3
#define DXL_UART_NUM        UART_NUM_1
#define PIN_DXL_TX          GPIO_NUM_43     // D6
#define PIN_DXL_RX          GPIO_NUM_44     // D7
#define PIN_DXL_DIR         GPIO_NUM_4      // D3 (Tx_Enable)
// Baudrate, IDs y demas parametros: ver motors_config.h

#endif // BOARD_PINS_H
