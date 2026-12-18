#ifndef REPLAY_H
#define REPLAY_H

// ============================================================================
//  MODO REPLAY: el EMG llega por el puerto serie desde el PC en lugar del ADC.
//
//  1 = la placa NO lee el ADC: toma las muestras que le manda replay_pc.py
//      (una linea por muestra, a 200 Hz). Todo lo demas es el flujo normal:
//      calibracion, ventana, modelo, compuerta, intent, motores y telemetria.
//      Nada se guarda en la placa: las muestras pasan por una cola de 64 y se descartan.
//  0 = firmware normal (ADC).
// ============================================================================
#define REPLAY_MODE 0

#include <stdbool.h>
#include "esp_err.h"

#if REPLAY_MODE

// Lanza la tarea que lee el serie. Llamar una vez, antes de arrancar el timer de muestreo.
void replay_init(void);

// Equivale a sensors_read(): entrega la muestra mas antigua de la cola.
// ESP_ERR_NOT_FOUND si aun no llego ninguna (ese tick se salta, como un tick sin dato).
esp_err_t replay_pop(int *emg_bicep, int *emg_tricep);

// true una sola vez por cada pulsacion de boton virtual enviada desde el PC
bool replay_take_button(void);

#endif // REPLAY_MODE
#endif // REPLAY_H
