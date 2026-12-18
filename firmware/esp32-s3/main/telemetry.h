#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stdint.h>
#include "intent.h"

typedef enum {
    JOINT_ELBOW   = 0,  // Motor ID 4
    JOINT_WRIST   = 1,  // Motor ID 2
    JOINT_GRIPPER = 2,  // Motor ID 1
    JOINT_COUNT
} joint_t;

void telemetry_init(void);

// Imprime una linea CSV cada 100 ms con probabilidades, estado, comando y articulacion activa
void telemetry_send_frame(int64_t t_ms,
                          const float ei_probs[3],
                          intent_class_t active_state,
                          intent_cmd_t cmd,
                          joint_t joint);

#endif // TELEMETRY_H
