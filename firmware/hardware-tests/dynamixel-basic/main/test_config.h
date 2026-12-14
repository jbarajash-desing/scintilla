#pragma once
#include <stdint.h>
// Ajustes de la prueba. Editar SOLO este archivo.

#define DXL_UART       UART_NUM_1
#define PIN_DXL_TX     21      // <- poner los pines que estas usando
#define PIN_DXL_RX     20
#define PIN_DXL_DIR    3
#define DXL_BAUD       115200
#define TIMEOUT_MS     20

static const uint8_t MOTORES[] = {1,2,4};   // IDs a probar (maximo 4)

#define TORQUE_LIMIT   300     // de 1023, solo para pruebas en vacio
#define SPEED_JOINT    100     // modo posicion (0 = maxima velocidad!)
#define STEP_UNITS     51      // ~15 grados (1023 unidades = 300 grados)
#define TORQUE_WHEEL   600
#define SPEED_WHEEL    150

#define RUN_POSICION   1       // cada motor por separado
#define RUN_SIMULTANEO 1       // todos a la vez (sync write)
#define RUN_WHEEL_TEST 0       // modo continuo con monitor
#define RUN_SWEEP      1       // orden -> velocidad medida
#define CAMBIAR_ID_A   0       // distinto de 0: asigna ese ID al UNICO motor conectado
#define ESCANEAR_BAUD    0     // 1: busca IDs y frecuencias en todo el bus
#define CAMBIAR_BAUD_A   1000000     // distinto de 0 (ej. 115200): cambia baud del UNICO motor
