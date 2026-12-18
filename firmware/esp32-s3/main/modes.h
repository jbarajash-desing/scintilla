#ifndef MODES_H
#define MODES_H

// ============================================================================
//  PANEL DE CONTROL: aqui se elige que hace el firmware al arrancar.
//  Cambia SOLO la linea APP_MODE (todo lo demas se deriva de ella).
// ============================================================================

#define MODE_LIVE     0   // Control en vivo: EMG -> clasificador -> motores
#define MODE_SHOW     1   // Demo por guion (sube/baja codo, muneca, abre/cierra mano). Ver show.c
#define MODE_CALIB    2   // Medir limites de muneca/pinza a mano (sin torque). Ver motors_config.h
#define MODE_ID_TEST  3   // Identificar motores uno a uno (el test de antes)
#define MODE_BENCH    4   // Prueba de banco de las 3 articulaciones, sin EMG
#define MODE_RAW_EMG  5   // Solo imprime el EMG crudo a 200 Hz (para grabador.py)

#define APP_MODE  MODE_SHOW

// Opciones de MODE_RAW_EMG: 1 = ademas mueve la articulacion activa en fases de 1 s
// (para medir el ruido que meten los motores al EMG). Con el brazo RELAJADO.
#define RAW_MOTOR_TEST  1

// ---- derivados (no tocar) ----
#define RAW_ADC_MODE        (APP_MODE == MODE_RAW_EMG)
#define MOTOR_ID_TEST_MODE  (APP_MODE == MODE_ID_TEST)
#define MOTOR_BENCH_MODE    (APP_MODE == MODE_BENCH)

#endif // MODES_H
