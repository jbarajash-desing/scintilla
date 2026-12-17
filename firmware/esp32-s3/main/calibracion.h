#ifndef CALIBRACION_H
#define CALIBRACION_H

#include <stdbool.h>

// Debe coincidir con el --norm usado en preparar_edge_impulse.py
// 0 = reposo, 1 = mvc (el que se uso para entrenar)
#define NORM_MVC 1

// Piso para la escala mvc (en entrenamiento, S05/S05B/S05T: 840 a 1100)
#define ESCALA_MIN 800.0f

// Bloquea hasta terminar. Cada fase empieza al pulsar el boton.
// Requiere que el timer de muestreo ya este corriendo en esta tarea.
void calibracion_ejecutar(bool (*boton)(void));

// Misma formula del entrenamiento. canal: 0 = biceps, 1 = triceps
float calibracion_normalizar(int crudo, int canal);

#endif
