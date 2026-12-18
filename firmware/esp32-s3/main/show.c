// ============================================================================
//  DEMO POR GUION (MODE_SHOW)
//
//  Para cambiar la demo edita SOLO la tabla GUION de abajo: una linea = un paso,
//  se ejecutan en orden. Las posiciones (GRIP_OPEN_POS, WRIST_A_POS...) y los
//  limites se ajustan en motors_config.h.
//
//    ESPERA(ms)       pausa (los motores siguen en lo suyo: el codo retiene solo)
//    CODO_SUBE(ms)    sube el codo durante ms milisegundos y se queda reteniendo
//    CODO_BAJA(ms)    baja el codo durante ms milisegundos y se queda reteniendo
//    MUNECA(pos)      lleva la muneca a la posicion pos (0-1023), a JOINT_SPEED
//    PINZA(pos)       lleva la pinza a la posicion pos (0-1023), a JOINT_SPEED
//
//  Notas:
//   - A JOINT_SPEED = 60 la muneca/pinza recorren ~135 unidades por segundo:
//     deja un ESPERA suficiente tras cada MUNECA()/PINZA() para que llegue.
//   - El codo NO tiene tope por software: procura que CODO_SUBE y CODO_BAJA sumen
//     el mismo tiempo para que el brazo vuelva a donde empezo.
//   - Una posicion fuera de limites se recorta y se avisa por consola.
// ============================================================================
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "show.h"
#include "actuators.h"

// El codo en modo continuo: segun tu prueba anterior, con ELBOW_DIR_SIGN=+1 la orden
// MOVE_NEG SUBE el antebrazo. Si inviertes ELBOW_DIR_SIGN estas dos se ajustan solas.
#define CMD_SUBE   ((ELBOW_DIR_SIGN > 0) ? INTENT_CMD_MOVE_NEG : INTENT_CMD_MOVE_POS)
#define CMD_BAJA   ((ELBOW_DIR_SIGN > 0) ? INTENT_CMD_MOVE_POS : INTENT_CMD_MOVE_NEG)

typedef enum { OP_ESPERA, OP_CODO_SUBE, OP_CODO_BAJA, OP_MUNECA, OP_PINZA } op_t;
typedef struct { op_t op; int val; } paso_t;

#define ESPERA(ms)     { OP_ESPERA,    (ms)  }
#define CODO_SUBE(ms)  { OP_CODO_SUBE, (ms)  }
#define CODO_BAJA(ms)  { OP_CODO_BAJA, (ms)  }
#define MUNECA(pos)    { OP_MUNECA,    (pos) }
#define PINZA(pos)     { OP_PINZA,     (pos) }

// ----------------------------------------------------------------------------
//  >>> EDITA AQUI <<<
// ----------------------------------------------------------------------------
static const paso_t GUION[] = {
    ESPERA(1000),

    // 1) Abrir y cerrar la mano
    PINZA(GRIP_OPEN_POS),     ESPERA(2000),
    PINZA(GRIP_CLOSED_POS),   ESPERA(1500),
    PINZA(GRIP_OPEN_POS),     ESPERA(2000),

    // 2) Subir el codo
    CODO_SUBE(20000),          ESPERA(1000),

    // 3) Girar la muneca a un lado, al otro y al centro
    MUNECA(WRIST_A_POS),      ESPERA(1500),
    MUNECA(WRIST_B_POS),      ESPERA(1500),
    MUNECA(WRIST_CENTER_POS), ESPERA(1000),

    // 4) Agarrar y soltar con el brazo arriba
    PINZA(GRIP_CLOSED_POS),   ESPERA(1500),
    PINZA(GRIP_OPEN_POS),     ESPERA(1000),

    // 5) Bajar el codo (mismo tiempo que al subir)
    CODO_BAJA(3000),          ESPERA(500),
};
// ----------------------------------------------------------------------------

#define PASO_CODO_MS  100   // el codo recibe una orden cada 100 ms (igual que en vivo)

static void codo_mover(intent_cmd_t cmd, int ms)
{
    for (int t = 0; t < ms; t += PASO_CODO_MS) {
        actuators_step(JOINT_ELBOW, cmd);
        vTaskDelay(pdMS_TO_TICKS(PASO_CODO_MS));
    }
    actuators_step(JOINT_ELBOW, INTENT_CMD_NONE);      // suelta y retiene
}

static void ejecutar_guion(void)
{
    const int n = (int)(sizeof(GUION) / sizeof(GUION[0]));
    for (int i = 0; i < n; i++) {
        const paso_t *p = &GUION[i];
        switch (p->op) {
        case OP_ESPERA:
            vTaskDelay(pdMS_TO_TICKS(p->val));
            break;
        case OP_CODO_SUBE:
            printf("# SHOW %d/%d: codo SUBE %d ms\n", i + 1, n, p->val);
            codo_mover(CMD_SUBE, p->val);
            break;
        case OP_CODO_BAJA:
            printf("# SHOW %d/%d: codo BAJA %d ms\n", i + 1, n, p->val);
            codo_mover(CMD_BAJA, p->val);
            break;
        case OP_MUNECA:
        case OP_PINZA: {
            joint_t j = (p->op == OP_MUNECA) ? JOINT_WRIST : JOINT_GRIPPER;
#if LIMITES_VERIFICADOS
            printf("# SHOW %d/%d: %s -> %d\n", i + 1, n, j == JOINT_WRIST ? "MUNECA" : "PINZA", p->val);
            actuators_goto(j, (uint16_t)p->val);
#else
            printf("# SHOW %d/%d: SALTADO (LIMITES_VERIFICADOS=0), no se mueve %s\n", i + 1, n,
                   j == JOINT_WRIST ? "la muneca" : "la pinza");
#endif
            break;
        }
        }
    }
}

void show_run(bool (*boton)(void))
{
    printf("# SHOW: demo por guion (%d pasos). Edita show.c para cambiarla\n",
           (int)(sizeof(GUION) / sizeof(GUION[0])));
#if !LIMITES_VERIFICADOS
    printf("# AVISO: LIMITES_VERIFICADOS=0 -> muneca y pinza NO se moveran. "
           "Mide los limites con APP_MODE=MODE_CALIB y pon LIMITES_VERIFICADOS=1\n");
#endif
    for (;;) {
        printf("# SHOW: sujeta el brazo y pulsa el boton para iniciar\n");
        while (!boton()) vTaskDelay(pdMS_TO_TICKS(10));
        ejecutar_guion();
        printf("# SHOW: terminado\n");
    }
}
