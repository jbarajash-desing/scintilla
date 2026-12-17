#include <stdbool.h>
#include "intent.h"

static intent_config_t s_cfg;
static intent_class_t s_active;
static intent_class_t s_pending;
static int s_pending_count;

void intent_config_default(intent_config_t *cfg)
{
    cfg->min_conf[INTENT_REST]    = 0.0f;
    cfg->min_conf[INTENT_BICEPS]  = 0.90f;
    cfg->min_conf[INTENT_TRICEPS] = 0.90f;
    cfg->confirm[INTENT_REST]     = 3;       // 300 ms para volver a reposo
    cfg->confirm[INTENT_BICEPS]   = 6;       // 600 ms
    cfg->confirm[INTENT_TRICEPS]  = 6;       // 600 ms
}

void intent_init(const intent_config_t *cfg)
{
    s_cfg = *cfg;
    s_active = INTENT_REST;
    s_pending = INTENT_REST;
    s_pending_count = 0;
}

intent_class_t intent_active(void)
{
    return s_active;
}

intent_cmd_t intent_update(const float probs[INTENT_CLASS_COUNT])
{
    // 1. Clase candidata: la mas probable, y si no llega a su confianza minima -> reposo
    intent_class_t cand = INTENT_REST;
    float best = probs[INTENT_REST];
    for (int c = 1; c < INTENT_CLASS_COUNT; c++) {
        if (probs[c] > best) {
            best = probs[c];
            cand = (intent_class_t)c;
        }
    }
    if (cand != INTENT_REST && best < s_cfg.min_conf[cand]) {
        cand = INTENT_REST;
    }

    // 2. Confirmacion por N ventanas seguidas
    if (cand == s_active) {
        s_pending_count = 0;
    } else {
        if (cand == s_pending) {
            s_pending_count++;
        } else {
            s_pending = cand;
            s_pending_count = 1;
        }
        if (s_pending_count >= s_cfg.confirm[cand]) {
            s_active = cand;
            s_pending_count = 0;
        }
    }

    // 3. Orden de salida
    if (s_active == INTENT_BICEPS) {
        return INTENT_CMD_MOVE_POS;
    } else if (s_active == INTENT_TRICEPS) {
        return INTENT_CMD_MOVE_NEG;
    }
    return INTENT_CMD_NONE;
}

intent_cmd_t intent_update_ei(const float ei_probs[INTENT_CLASS_COUNT])
{
    // Edge Impulse: [0]=biceps, [1]=reposo, [2]=triceps
    float mapped[INTENT_CLASS_COUNT] = {
        [INTENT_REST]    = ei_probs[1],
        [INTENT_BICEPS]  = ei_probs[0],
        [INTENT_TRICEPS] = ei_probs[2],
    };
    return intent_update(mapped);
}
