#include <stdio.h>
#include "telemetry.h"
#include "motors_config.h"

static const char *s_state_names[INTENT_CLASS_COUNT] = {
    "REST", "BICEPS", "TRICEPS"
};

static const char *s_cmd_names[] = {
    "NONE", "MOVE_POS", "MOVE_NEG"
};

static const char *s_joint_names[JOINT_COUNT] = {
    "CODO", "MUNECA", "PINZA"
};

static const uint8_t s_joint_ids[JOINT_COUNT] = { DXL_ID_ELBOW, DXL_ID_WRIST, DXL_ID_GRIPPER };

void telemetry_init(void)
{
    printf("t_ms,p_biceps,p_reposo,p_triceps,estado,comando,articulacion,motor_id\n");
}

void telemetry_send_frame(int64_t t_ms,
                          const float ei_probs[3],
                          intent_class_t active_state,
                          intent_cmd_t cmd,
                          joint_t joint)
{
    printf("%lld,%.3f,%.3f,%.3f,%s,%s,%s,%u\n",
           (long long)t_ms,
           ei_probs[0], ei_probs[1], ei_probs[2],
           s_state_names[active_state],
           s_cmd_names[cmd],
           s_joint_names[joint],
           s_joint_ids[joint]);
}
