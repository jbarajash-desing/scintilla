#ifndef MOTORS_CONFIG_H
#define MOTORS_CONFIG_H

#include "modes.h"   // APP_MODE (que hace el firmware al arrancar)

// ============================================================================
//  CONFIGURACION DE LOS MOTORES  -  editar SOLO este archivo para calibrar
//  contra el montaje fisico (IDs, sentidos, limites, velocidades, torque).
//  Los pines del bus estan en board_pins.h.
// ============================================================================

// ---------------------------------------------------------------------------
// 1. BUS
// ---------------------------------------------------------------------------
#define DXL_BAUDRATE            115200   // Si dudas, corre scan_baud antes
#define DXL_TIMEOUT_MS          20       // Espera maxima de respuesta por intento
#define DXL_RETRIES             3        // Intentos por transaccion antes de dar fallo

// ---------------------------------------------------------------------------
// 2. IDS (cambiar aqui si reasignas motores)
// ---------------------------------------------------------------------------
#define DXL_ID_ELBOW            4
#define DXL_ID_WRIST            2
#define DXL_ID_GRIPPER          1

// ---------------------------------------------------------------------------
// 3. SENTIDOS  (+1 o -1)
//    +1: biceps (MOVE_POS) aumenta la posicion del motor (giro CCW)
//    -1: biceps gira el motor al reves (CW)
//    Si una articulacion se mueve al reves de lo esperado, invertir su signo.
// ---------------------------------------------------------------------------
#define ELBOW_DIR_SIGN          (+1)
#define WRIST_DIR_SIGN          (+1)
#define GRIP_DIR_SIGN           (+1)

// ---------------------------------------------------------------------------
// 4. CODO (ID 4) - modo continuo (wheel) por la transmision
// ---------------------------------------------------------------------------
#define ELBOW_TORQUE_LIMIT      1023     // 0-1023. PRUEBAS: 300. Subir a 600 cuando todo este verificado
#define ELBOW_SPEED             180      // 0-1023 (1 unidad = 0.111 rpm)

// Retencion en reposo: el codo corrige su posicion para que el brazo no caiga.
// Funciona leyendo la posicion actual (0-1023) y empujando contra la deriva.
#define ELBOW_HOLD_ENABLE       1        // 0 = solo velocidad 0 al soltar (no retiene)
#define ELBOW_SETTLE_MS         150      // Espera tras soltar antes de fijar la posicion a retener
#define ELBOW_HOLD_PERIOD_MS    20       // Periodo del lazo de retencion
#define ELBOW_HOLD_KP           4        // Velocidad por unidad de error (subir si cede, bajar si oscila)
#define ELBOW_HOLD_DEADBAND     6        // Error (unidades, 1 = 0.29 grados) que se ignora
#define ELBOW_HOLD_MIN_SPEED    30       // Velocidad minima de correccion (vence friccion/holgura)
#define ELBOW_HOLD_MAX_SPEED    120      // Velocidad maxima de correccion
#define ELBOW_STEP_TIMEOUT_MS   400      // Si no llegan ordenes mientras se mueve, se detiene y retiene

// Zona muerta del potenciometro del AX-12A (~300-360 grados): con la reduccion 7:1 el motor
// da varias vueltas y puede quedar parado ahi, donde la lectura es inestable. Si la posicion
// leida esta a menos de este margen de 0 o 1023, NO se retiene en esa parada.
#define ELBOW_DEADZONE_MARGIN   20       // Unidades (1 = 0.29 grados del eje del motor)

// ---------------------------------------------------------------------------
// 5. MUNECA (ID 2) y PINZA (ID 1) - modo posicion con limites
//    Posicion: 0-1023 (512 = 150 grados, 1 unidad = 0.29 grados)
// ---------------------------------------------------------------------------
// !!! LIMITES FISICOS: miden con APP_MODE = MODE_CALIB (las articulaciones se sueltan y se
// imprimen sus posiciones al moverlas a mano). Pulsa el boton al llegar a cada tope y copia
// aqui los valores sugeridos. Se escriben tambien en la EEPROM del motor.
// Despues de pegarlos y comprobar las POSES de abajo, pon LIMITES_VERIFICADOS en 1.
#define LIMITES_VERIFICADOS     1       // 0 = el SHOW NO mueve muneca ni pinza (valores sin medir)

#if APP_MODE == MODE_CALIB
// En calibracion el rango es total para que el motor no se mueva solo hacia un limite viejo
#define WRIST_POS_MIN           0
#define WRIST_POS_MAX           1023
#define GRIP_POS_MIN      588
#define GRIP_POS_MAX      871

#else
#define WRIST_POS_MIN           750      // medido en MODE_CALIB (tope 735..1021, margen 15)
#define WRIST_POS_MAX           1006
#define GRIP_POS_MIN            588      // medido en MODE_CALIB
#define GRIP_POS_MAX            871
#endif

// Poses usadas por el SHOW (show.c). Deben quedar DENTRO de los limites de arriba.
// Ajustalas con lo que leas en MODE_CALIB (pon la mano abierta, lee; cerrada, lee...).
#define GRIP_CLOSED_POS   871
#define GRIP_OPEN_POS     588
#define WRIST_CENTER_POS        878      // centro del rango medido (750..1006)
#define WRIST_A_POS             786      // un lado del giro (centro - 92)
#define WRIST_B_POS             970      // el otro lado (centro + 92)

// MODE_CALIB
#define CALIB_MARGIN_UNITS      15       // Margen que se deja respecto al tope medido (unidades)
#define CALIB_FREE_ELBOW        0        // 1 = tambien suelta el codo (el antebrazo CAE; sujetalo)

// Calibracion MOTORIZADA de muneca o pinza (el motor la mueve solo; el boton marca cada tope):
#define CALIB_JOG_JOINT         1        // 1 = MUNECA, 2 = PINZA, -1 = a mano (sin torque)
#define CALIB_JOG_DIR_INICIAL   (+1)     // Primer sentido (+1 o -1). Si va al lado que no quieres, da igual
#define CALIB_JOG_SPEED         40       // Velocidad del recorrido (~90 unidades/s)
#define CALIB_JOG_TORQUE        400      // Torque durante el recorrido
#define CALIB_JOG_LEAD          12       // La meta va 12 unidades por delante de la posicion real

#define JOINT_TORQUE_LIMIT      400      // Torque de muneca y pinza (0-1023). PRUEBAS: 300; luego 600
#define JOINT_SPEED             60       // Velocidad de muneca y pinza (0 = maxima, no usar). PRUEBAS: 60; luego 120
#define JOINT_STEP_UNITS        6        // Incremento por ventana de 100 ms (~1.7 grados). PRUEBAS: 6; luego 12

// ---------------------------------------------------------------------------
// 6. FEEDBACK (vibracion al cambiar de articulacion)
// ---------------------------------------------------------------------------
#define BUZZ_ELBOW_SPEED        140
#define BUZZ_ELBOW_PULSE_MS     35
#define BUZZ_POS_UNITS          15       // Amplitud en muneca/pinza
#define BUZZ_POS_PULSE_MS       45

// ---------------------------------------------------------------------------
// 7. MARCADORES DE FALLO
//    Todo fallo se imprime como linea "# FALLO ..." (el # lo ignoran los scripts CSV)
// ---------------------------------------------------------------------------
#define HEALTH_PERIOD_MS        500      // Se revisa un motor cada este tiempo (rotando)
#define TEMP_WARN_C             60       // Solo aviso
#define TEMP_CUT_C              68       // Corta el torque del motor (el AX-12A se apaga solo a 70)
#define TEMP_RESUME_C           55       // Reanuda cuando baja de este valor
#define VOLT_MIN_DV             95       // Decivoltios: 95 = 9.5 V (se informa, no corta)
#define VOLT_MAX_DV             125      // 12.5 V
#define COMM_FAIL_LIMIT         3        // Transacciones fallidas seguidas para dar el motor por caido
#define RECOVER_PERIOD_MS       2000     // Cada cuanto se reintenta un motor caido

// ---------------------------------------------------------------------------
// 8. TAREA DE MOTORES (no suele hacer falta tocar)
// ---------------------------------------------------------------------------
#define ACT_TASK_STACK          5120
#define ACT_TASK_PRIO           2
#define ACT_TASK_CORE           1        // El muestreo EMG corre en el nucleo 0

// ---------------------------------------------------------------------------
// 9. PRUEBA DE BANCO (APP_MODE = MODE_BENCH, sin EMG): al arrancar recorre cada articulacion
//    moviendola en ambos sentidos, para verificar IDs, sentidos y retencion.
// ---------------------------------------------------------------------------
#define BENCH_MOVE_STEPS        10       // Ventanas de 100 ms por fase (10 = 1 s). Bajar si el codo recorre mucho
#define MOTOR_BENCH_ONLY        0        // -1 = los 3 (0 = solo codo, 1 = muneca, 2 = pinza)

// ---------------------------------------------------------------------------
// 10. PRUEBA DE IDENTIFICACION (APP_MODE = MODE_ID_TEST, sin EMG): prueba UN motor a la vez, esperando el boton
//     entre uno y otro. Cada motor vibra, se mueve un poco en cada sentido y se imprime
//     la posicion antes/despues, para saber que ID corresponde a que pieza del montaje
//     y si el sentido coincide con *_DIR_SIGN.
// ---------------------------------------------------------------------------
#define MOTOR_ID_TEST_ONLY      (-1)     // -1 = los 3 (0 = codo, 1 = muneca, 2 = pinza)
#define ID_TEST_STEPS           22       // Ventanas de 100 ms por sentido (5 = 0.5 s)

#endif // MOTORS_CONFIG_H
