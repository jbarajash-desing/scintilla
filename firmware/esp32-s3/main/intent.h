#ifndef INTENT_H
#define INTENT_H

#include <stdbool.h>

// Decide que orden ejecutar a partir de las probabilidades del modelo.
// Logica pura (sin ESP-IDF): se prueba en el PC con gcc.
//
// Se llama una vez por ventana (cada 100 ms). Reglas:
//  - Una clase solo cuenta si su probabilidad supera min_conf.
//  - Para activarla hacen falta N ventanas seguidas (confirm).
//  - BICEPS / TRICEPS: mientras estan activas, se emite MOVE_POS / MOVE_NEG en cada ventana.

typedef enum {
    INTENT_REST = 0,
    INTENT_BICEPS,
    INTENT_TRICEPS,
    INTENT_CLASS_COUNT
} intent_class_t;

typedef enum {
    INTENT_CMD_NONE = 0,
    INTENT_CMD_MOVE_POS,     // biceps
    INTENT_CMD_MOVE_NEG      // triceps
} intent_cmd_t;

typedef struct {
    float min_conf[INTENT_CLASS_COUNT];   // REST se ignora
    int   confirm[INTENT_CLASS_COUNT];    // REST = ventanas para volver a reposo
} intent_config_t;

void intent_config_default(intent_config_t *cfg);
void intent_init(const intent_config_t *cfg);

// probs[] indexado por intent_class_t: [REST, BICEPS, TRICEPS]
intent_cmd_t intent_update(const float probs[INTENT_CLASS_COUNT]);

// Reordena salida alfabetica de Edge Impulse [biceps, reposo, triceps] y llama a intent_update()
intent_cmd_t intent_update_ei(const float ei_probs[INTENT_CLASS_COUNT]);

intent_class_t intent_active(void);

#endif // INTENT_H
