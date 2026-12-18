#ifndef ACTUATORS_H
#define ACTUATORS_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "intent.h"
#include "telemetry.h"
#include "motors_config.h"   // IDs, sentidos, limites, velocidades (editable)

// Banderas de fallo por articulacion (mascara de bits)
#define ACT_FAULT_COMM       (1u << 0)   // Sin respuesta en el bus (motor caido)
#define ACT_FAULT_HW_ERROR   (1u << 1)   // El motor reporto un error de hardware (sobrecarga, voltaje...)
#define ACT_FAULT_OVERHEAT   (1u << 2)   // Torque cortado por temperatura
#define ACT_FAULT_TEMP_WARN  (1u << 3)   // Temperatura alta (solo aviso)
#define ACT_FAULT_VOLT_LOW   (1u << 4)   // Voltaje por debajo de VOLT_MIN_DV
#define ACT_FAULT_VOLT_HIGH  (1u << 5)   // Voltaje por encima de VOLT_MAX_DV
#define ACT_FAULT_CONFIG     (1u << 6)   // No se pudo configurar/verificar el motor

// Instala el bus, configura los 3 motores y lanza la tarea de motores.
// Un motor que falla NO aborta el arranque: queda marcado y se imprime "# FALLO ...".
// Devuelve error solo si no se pudo crear el bus o la tarea.
esp_err_t actuators_init(void);

// Las funciones siguientes NO bloquean: encolan la orden para la tarea de motores.

// Detiene el codo y lo retiene en su posicion actual.
void actuators_stop_all(void);

// Micro-vibracion en el motor seleccionado (feedback tactil al cambiar de articulacion)
void actuators_buzz_joint(joint_t joint);

// Llamar cada 100 ms con la articulacion activa y la orden del clasificador
void actuators_step(joint_t joint, intent_cmd_t cmd);

// Muneca o pinza: ir a una posicion absoluta (0-1023, se recorta a los limites).
// No bloquea. No aplica al codo (modo continuo): para el codo usa actuators_step().
void actuators_goto(joint_t joint, uint16_t pos);

// MODE_CALIB: suelta muneca y pinza (sin torque) e imprime sus posiciones; _mark() fija
// la lectura actual e imprime los limites sugeridos (llamar al pulsar el boton).
void actuators_free_start(void);
void actuators_free_mark(void);

// Consulta de estado (seguro desde cualquier tarea)
uint32_t actuators_faults(joint_t joint);   // 0 = sin fallos
bool     actuators_all_ok(void);

// Prueba de banco: mueve cada articulacion en ambos sentidos (bloquea al llamador)
void actuators_bench(void);

// Prueba de identificacion de UN motor: vibra, se mueve en ambos sentidos e imprime
// posicion antes/despues y si el sentido coincide con *_DIR_SIGN (bloquea al llamador)
void actuators_id_test(joint_t joint);

#endif // ACTUATORS_H
