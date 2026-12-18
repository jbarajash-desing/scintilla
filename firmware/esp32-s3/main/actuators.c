// Control de los Dynamixel AX-12A (protocolo 1.0) desde la ESP32-S3.
//
// Todo el acceso al bus ocurre en UNA tarea (act_task, nucleo 1), asi el lazo de
// muestreo EMG de 5 ms nunca queda bloqueado esperando al UART. Las funciones
// publicas solo encolan ordenes.
//
// Parametros editables (IDs, sentidos, limites, velocidades): motors_config.h
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/uart.h"
#include "esp_timer.h"

#include "actuators.h"
#include "board_pins.h"
#include "dxl_proto.h"

#define DXL_E_OFFLINE   (-9)    // Motor marcado como caido: no se toca el bus
#define WORD_UNKNOWN    0xFFFF  // "no se cual fue la ultima velocidad escrita"

// ---------------------------------------------------------------------------
// Estado por motor
// ---------------------------------------------------------------------------
typedef struct {
    const char *name;
    uint8_t     id;
    volatile uint32_t faults;   // ACT_FAULT_* (se lee desde otras tareas)
    bool        online;         // responde en el bus
    bool        ready;          // configurado y verificado
    bool        torque_cut;     // torque cortado por temperatura
    int         comm_fails;     // transacciones fallidas seguidas
    uint8_t     err_seen;       // ultimo byte de error recibido del motor
    uint8_t     err_reported;   // ultimo byte de error que ya se imprimio
    int64_t     next_recover_ms;
} motor_t;

static motor_t s_m[JOINT_COUNT] = {
    [JOINT_ELBOW]   = { .name = "CODO",   .id = DXL_ID_ELBOW },
    [JOINT_WRIST]   = { .name = "MUNECA", .id = DXL_ID_WRIST },
    [JOINT_GRIPPER] = { .name = "PINZA",  .id = DXL_ID_GRIPPER },
};

static const int      s_sign[JOINT_COUNT] = { ELBOW_DIR_SIGN, WRIST_DIR_SIGN, GRIP_DIR_SIGN };
static const uint16_t s_pmin[JOINT_COUNT] = { 0, WRIST_POS_MIN, GRIP_POS_MIN };
static const uint16_t s_pmax[JOINT_COUNT] = { 0, WRIST_POS_MAX, GRIP_POS_MAX };
static uint16_t       s_goal[JOINT_COUNT];      // meta actual (muneca y pinza)

// Codo (modo continuo)
typedef enum { EL_HOLD = 0, EL_MOVING, EL_SETTLING } el_state_t;
static el_state_t s_el_state = EL_HOLD;
static bool       s_hold_valid;
static uint16_t   s_hold_target;
static uint16_t   s_el_last_word = WORD_UNKNOWN;
static int64_t    s_el_settle_until, s_el_last_cmd_ms, s_el_hold_next;

// Cola de ordenes hacia la tarea
typedef enum { MSG_STEP, MSG_BUZZ, MSG_STOP, MSG_IDTEST, MSG_GOTO, MSG_FREE } msg_type_t;
typedef struct { msg_type_t type; joint_t joint; intent_cmd_t cmd; uint16_t pos; } act_msg_t;
static QueueHandle_t s_queue;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---------------------------------------------------------------------------
// Fallos: se imprime una linea "# FALLO ..." la primera vez que aparece
// ---------------------------------------------------------------------------
static void fault_raise(joint_t j, uint32_t flag, const char *fmt, ...)
{
    motor_t *m = &s_m[j];
    bool nuevo = !(m->faults & flag);
    m->faults |= flag;
    if (!nuevo) return;
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    printf("# FALLO %s (ID %u): %s\n", m->name, m->id, msg);
}

static void fault_clear(joint_t j, uint32_t flag, const char *msg)
{
    motor_t *m = &s_m[j];
    if (!(m->faults & flag)) return;
    m->faults &= ~flag;
    printf("# RECUPERADO %s (ID %u): %s\n", m->name, m->id, msg);
}

static const char *const ERR_NAMES[7] = {
    "voltaje fuera de rango", "limite de angulo", "sobretemperatura", "valor fuera de rango",
    "checksum", "sobrecarga", "instruccion invalida"
};

static void err_text(uint8_t e, char *buf, size_t n)
{
    size_t k = 0;
    buf[0] = 0;
    for (int i = 0; i < 7 && k < n; i++) {
        if (e & (1u << i)) {
            k += snprintf(buf + k, n - k, "%s%s", k ? ", " : "", ERR_NAMES[i]);
        }
    }
}

// ---------------------------------------------------------------------------
// Capa de bus (identica a la que funciono en el C3, con reintentos)
// ---------------------------------------------------------------------------
// Un intento. 0 = ok; -1 sin respuesta; -2/-3 paquete invalido; -4 respondio otro ID
static int txrx_once(uint8_t id, uint8_t instr, const uint8_t *p, size_t n,
                     size_t resp_n, uint8_t *err, uint8_t *out)
{
    uint8_t tx[24], rx[24];
    size_t len = dxl_build_packet(tx, id, instr, p, n);
    uart_flush_input(DXL_UART_NUM);
    uart_write_bytes(DXL_UART_NUM, tx, len);
    uart_wait_tx_done(DXL_UART_NUM, pdMS_TO_TICKS(10));

    size_t esperado = 6 + resp_n;
    int got = uart_read_bytes(DXL_UART_NUM, rx, esperado, pdMS_TO_TICKS(DXL_TIMEOUT_MS));
    if (got < (int)esperado) return -1;

    uint8_t rid;
    const uint8_t *rp;
    size_t rn;
    int r = dxl_parse_status(rx, got, &rid, err, &rp, &rn);
    if (r) return r;
    if (rid != id) return -4;
    if (out && rn) memcpy(out, rp, rn);
    return 0;
}

static int txrx(uint8_t id, uint8_t instr, const uint8_t *p, size_t n,
                size_t resp_n, uint8_t *err, uint8_t *out)
{
    int r = -1;
    *err = 0;
    for (int i = 0; i < DXL_RETRIES && r != 0; i++) {
        r = txrx_once(id, instr, p, n, resp_n, err, out);
    }
    return r;
}

static void mark_offline(joint_t j)
{
    motor_t *m = &s_m[j];
    m->online = false;
    m->ready = false;
    m->next_recover_ms = now_ms() + RECOVER_PERIOD_MS;
    fault_raise(j, ACT_FAULT_COMM, "sin respuesta en el bus (%d transacciones fallidas)", m->comm_fails);
    if (j == JOINT_ELBOW) {
        s_el_state = EL_HOLD;
        s_hold_valid = false;
        s_el_last_word = WORD_UNKNOWN;
        printf("# AVISO: el CODO quedo sin control ni retencion\n");
    }
}

// Transaccion a nivel de articulacion: cuenta fallos y procesa el byte de error del motor
static int jtxrx(joint_t j, uint8_t instr, const uint8_t *p, size_t n,
                 size_t resp_n, uint8_t *out)
{
    motor_t *m = &s_m[j];
    if (!m->online) return DXL_E_OFFLINE;

    uint8_t err = 0;
    int r = txrx(m->id, instr, p, n, resp_n, &err, out);
    if (r != 0) {
        if (++m->comm_fails >= COMM_FAIL_LIMIT) mark_offline(j);
        return r;
    }
    m->comm_fails = 0;
    m->err_seen = err;
    if (err && err != m->err_reported) {
        char t[128];
        err_text(err, t, sizeof(t));
        m->err_reported = err;
        if (err & (0x01 | 0x04 | 0x20)) {   // voltaje, sobretemperatura, sobrecarga
            fault_raise(j, ACT_FAULT_HW_ERROR, "error del motor 0x%02X: %s", err, t);
        } else {
            printf("# AVISO %s (ID %u): el motor reporto 0x%02X: %s\n", m->name, m->id, err, t);
        }
    }
    return 0;
}

static int jwrite8(joint_t j, uint8_t reg, uint8_t v)
{
    uint8_t p[2] = { reg, v };
    return jtxrx(j, DXL_INST_WRITE, p, 2, 0, NULL);
}

static int jwrite16(joint_t j, uint8_t reg, uint16_t v)
{
    uint8_t p[3] = { reg, (uint8_t)(v & 0xFF), (uint8_t)(v >> 8) };
    return jtxrx(j, DXL_INST_WRITE, p, 3, 0, NULL);
}

static int jread(joint_t j, uint8_t reg, uint8_t len, uint8_t *out)
{
    uint8_t p[2] = { reg, len };
    return jtxrx(j, DXL_INST_READ, p, 2, len, out);
}

static int jread16(joint_t j, uint8_t reg, uint16_t *v)
{
    uint8_t d[2];
    int r = jread(j, reg, 2, d);
    if (r == 0) *v = (uint16_t)(d[0] | (d[1] << 8));
    return r;
}

// Posicion cerca del borde 0/1023 del potenciometro: lectura poco fiable (zona muerta)
static bool pos_near_deadzone(uint16_t pos)
{
    return pos < ELBOW_DEADZONE_MARGIN || pos > (1023 - ELBOW_DEADZONE_MARGIN);
}

static uint16_t clamp_u16(int val, uint16_t lo, uint16_t hi)
{
    if (val < lo) return lo;
    if (val > hi) return hi;
    return (uint16_t)val;
}

// Registro EEPROM (limites): solo se escribe si difiere, para no desgastar la memoria
static bool ensure16(joint_t j, uint8_t reg, uint16_t want)
{
    uint16_t cur;
    if (jread16(j, reg, &cur) == 0 && cur == want) return true;
    if (jwrite16(j, reg, want) != 0) return false;
    vTaskDelay(pdMS_TO_TICKS(15));
    return jread16(j, reg, &cur) == 0 && cur == want;
}

// Registro RAM con verificacion por lectura
static bool set16_verified(joint_t j, uint8_t reg, uint16_t want)
{
    uint16_t cur;
    if (jwrite16(j, reg, want) != 0) return false;
    return jread16(j, reg, &cur) == 0 && cur == want;
}

static bool set8_verified(joint_t j, uint8_t reg, uint8_t want)
{
    uint8_t cur;
    if (jwrite8(j, reg, want) != 0) return false;
    return jread(j, reg, 1, &cur) == 0 && cur == want;
}

// ---------------------------------------------------------------------------
// Configuracion de cada motor (se repite al recuperar un motor caido)
// ---------------------------------------------------------------------------
static bool config_joint(joint_t j)
{
    bool ok = true;

    if (j == JOINT_ELBOW) {
        // Modo continuo (wheel): limites CW = CCW = 0
        ok &= ensure16(j, DXL_REG_CW_LIMIT, 0);
        ok &= ensure16(j, DXL_REG_CCW_LIMIT, 0);
        ok &= set16_verified(j, DXL_REG_TORQUE_LIMIT, ELBOW_TORQUE_LIMIT);
        ok &= (jwrite16(j, DXL_REG_MOVING_SPEED, 0) == 0);
        ok &= set8_verified(j, DXL_REG_TORQUE_EN, 1);
        s_el_last_word = 0;
        s_el_state = EL_HOLD;
        uint16_t pos;
        if (jread16(j, DXL_REG_PRESENT_POS, &pos) == 0) {
            s_hold_target = pos;                 // retener donde este al arrancar
            s_hold_valid = ELBOW_HOLD_ENABLE && !pos_near_deadzone(pos);
            if (ELBOW_HOLD_ENABLE && !s_hold_valid) {
                printf("# AVISO: codo cerca de la zona muerta del potenciometro (pos %u): sin retencion hasta el proximo movimiento\n", pos);
            }
            s_el_hold_next = now_ms();
        } else {
            s_hold_valid = false;
            ok = false;
        }
    } else {
        // Modo posicion con limites
        ok &= ensure16(j, DXL_REG_CW_LIMIT, s_pmin[j]);
        ok &= ensure16(j, DXL_REG_CCW_LIMIT, s_pmax[j]);
        ok &= set16_verified(j, DXL_REG_TORQUE_LIMIT, JOINT_TORQUE_LIMIT);
        ok &= (jwrite16(j, DXL_REG_MOVING_SPEED, JOINT_SPEED) == 0);
        uint16_t pos;
        if (jread16(j, DXL_REG_PRESENT_POS, &pos) == 0) {
            s_goal[j] = clamp_u16(pos, s_pmin[j], s_pmax[j]);
        } else {
            s_goal[j] = (s_pmin[j] + s_pmax[j]) / 2;
            ok = false;
        }
        ok &= (jwrite16(j, DXL_REG_GOAL_POS, s_goal[j]) == 0);
        ok &= set8_verified(j, DXL_REG_TORQUE_EN, 1);
    }

    s_m[j].ready = ok && s_m[j].online;
    if (s_m[j].ready) {
        fault_clear(j, ACT_FAULT_CONFIG, "configurado y verificado");
    } else if (s_m[j].online) {
        fault_raise(j, ACT_FAULT_CONFIG, "no se pudo configurar/verificar (limites, torque o posicion)");
    }
    return s_m[j].ready;
}

static bool usable(joint_t j)
{
    return s_m[j].online && s_m[j].ready && !s_m[j].torque_cut;
}

// ---------------------------------------------------------------------------
// CODO: movimiento continuo + retencion en reposo
// ---------------------------------------------------------------------------
static void elbow_write_word(uint16_t word)
{
    if (word == s_el_last_word) return;      // no saturar el bus
    if (jwrite16(JOINT_ELBOW, DXL_REG_MOVING_SPEED, word) == 0) {
        s_el_last_word = word;
    } else {
        s_el_last_word = WORD_UNKNOWN;       // forzar reintento
    }
}

// Palabra de velocidad: bits 0-9 magnitud, bit 10 sentido (1 = CW)
static uint16_t elbow_word(int mag, bool ccw)
{
    return (uint16_t)(mag | (ccw ? 0 : 0x400));
}

// Orden del clasificador para el codo (NONE = soltar y retener)
static void elbow_command(intent_cmd_t cmd, int64_t now)
{
    if (!usable(JOINT_ELBOW)) return;

    if (cmd != INTENT_CMD_NONE) {
        bool ccw = ((cmd == INTENT_CMD_MOVE_POS) == (ELBOW_DIR_SIGN > 0));
        elbow_write_word(elbow_word(ELBOW_SPEED, ccw));
        s_el_state = EL_MOVING;
        s_el_last_cmd_ms = now;
    } else if (s_el_state == EL_MOVING) {
        elbow_write_word(0);
        s_el_state = EL_SETTLING;
        s_el_settle_until = now + ELBOW_SETTLE_MS;
    }
}

static void elbow_hold_step(void)
{
    uint16_t pos;
    if (jread16(JOINT_ELBOW, DXL_REG_PRESENT_POS, &pos) != 0) return;
    if (pos_near_deadzone(pos)) {            // lectura poco fiable: no corregir a ciegas
        elbow_write_word(0);
        return;
    }

    int err = (int)s_hold_target - (int)pos;
    if (err > 512)  err -= 1024;             // camino corto en el circulo 0-1023
    if (err < -512) err += 1024;

    uint16_t word = 0;
    if (abs(err) > ELBOW_HOLD_DEADBAND) {
        int mag = abs(err) * ELBOW_HOLD_KP;
        if (mag < ELBOW_HOLD_MIN_SPEED) mag = ELBOW_HOLD_MIN_SPEED;
        if (mag > ELBOW_HOLD_MAX_SPEED) mag = ELBOW_HOLD_MAX_SPEED;
        word = elbow_word(mag, err > 0);     // posicion por debajo de la meta -> CCW
    }
    elbow_write_word(word);
}

static void elbow_tick(int64_t now)
{
    if (!usable(JOINT_ELBOW)) return;

    switch (s_el_state) {
    case EL_MOVING:
        if (now - s_el_last_cmd_ms > ELBOW_STEP_TIMEOUT_MS) {
            printf("# AVISO: sin ordenes mientras el codo se movia; se detiene y retiene\n");
            elbow_command(INTENT_CMD_NONE, now);
        }
        break;
    case EL_SETTLING:
        if (now >= s_el_settle_until) {
            uint16_t pos;
            if (jread16(JOINT_ELBOW, DXL_REG_PRESENT_POS, &pos) == 0) {
                s_hold_target = pos;
                s_hold_valid = ELBOW_HOLD_ENABLE && !pos_near_deadzone(pos);
                if (ELBOW_HOLD_ENABLE && !s_hold_valid) {
                    printf("# AVISO: codo parado cerca de la zona muerta del potenciometro (pos %u): sin retencion en esta parada\n", pos);
                }
            } else {
                s_hold_valid = false;
            }
            s_el_state = EL_HOLD;
            s_el_hold_next = now;
        }
        break;
    case EL_HOLD:
        if (ELBOW_HOLD_ENABLE && s_hold_valid && now >= s_el_hold_next) {
            s_el_hold_next = now + ELBOW_HOLD_PERIOD_MS;
            elbow_hold_step();
        }
        break;
    }
}

// ---------------------------------------------------------------------------
// MUNECA / PINZA: pasos en modo posicion (el torque retiene solo)
// ---------------------------------------------------------------------------
static void pos_step(joint_t j, intent_cmd_t cmd)
{
    if (cmd == INTENT_CMD_NONE || !usable(j)) return;
    int dir = (cmd == INTENT_CMD_MOVE_POS) ? +1 : -1;
    dir *= s_sign[j];
    uint16_t next = clamp_u16((int)s_goal[j] + dir * JOINT_STEP_UNITS, s_pmin[j], s_pmax[j]);
    if (next != s_goal[j] && jwrite16(j, DXL_REG_GOAL_POS, next) == 0) {
        s_goal[j] = next;
    }
}

static void apply_step(joint_t joint, intent_cmd_t cmd)
{
    // El codo siempre recibe orden: si la articulacion activa es otra, se le dice "soltar y retener"
    elbow_command(joint == JOINT_ELBOW ? cmd : INTENT_CMD_NONE, now_ms());
    if (joint != JOINT_ELBOW) pos_step(joint, cmd);
}

// ---------------------------------------------------------------------------
// Vibracion de feedback al cambiar de articulacion (bloquea solo la tarea de motores)
// ---------------------------------------------------------------------------
static void do_buzz(joint_t j)
{
    if (!usable(j)) {
        printf("# AVISO: %s no disponible (banderas de fallo 0x%02X), no vibra\n", s_m[j].name,
               (unsigned)s_m[j].faults);
        return;
    }

    // Congelar el codo mientras vibra otra cosa (y recordar donde retenerlo)
    bool had_target = (s_el_state == EL_HOLD && s_hold_valid);
    uint16_t saved_target = s_hold_target;
    if (usable(JOINT_ELBOW)) elbow_write_word(0);
    s_el_state = EL_HOLD;
    s_hold_valid = false;

    if (j == JOINT_ELBOW) {
        for (int i = 0; i < 2; i++) {
            elbow_write_word(elbow_word(BUZZ_ELBOW_SPEED, true));
            vTaskDelay(pdMS_TO_TICKS(BUZZ_ELBOW_PULSE_MS));
            elbow_write_word(elbow_word(BUZZ_ELBOW_SPEED, false));
            vTaskDelay(pdMS_TO_TICKS(BUZZ_ELBOW_PULSE_MS));
        }
        elbow_write_word(0);
    } else {
        uint16_t up = clamp_u16((int)s_goal[j] + BUZZ_POS_UNITS, s_pmin[j], s_pmax[j]);
        uint16_t dn = clamp_u16((int)s_goal[j] - BUZZ_POS_UNITS, s_pmin[j], s_pmax[j]);
        jwrite16(j, DXL_REG_GOAL_POS, up);
        vTaskDelay(pdMS_TO_TICKS(BUZZ_POS_PULSE_MS));
        jwrite16(j, DXL_REG_GOAL_POS, dn);
        vTaskDelay(pdMS_TO_TICKS(BUZZ_POS_PULSE_MS));
        jwrite16(j, DXL_REG_GOAL_POS, s_goal[j]);
    }

    // Reanudar la retencion del codo
    if (usable(JOINT_ELBOW)) {
        if (had_target) {
            s_hold_target = saved_target;
            s_hold_valid = true;
            s_el_state = EL_HOLD;
            s_el_hold_next = now_ms();
        } else {
            s_el_state = EL_SETTLING;
            s_el_settle_until = now_ms() + ELBOW_SETTLE_MS;
        }
    }
}

// ---------------------------------------------------------------------------
// Supervision: temperatura, voltaje, torque y recuperacion de motores caidos
// ---------------------------------------------------------------------------
static void health_check(joint_t j)
{
    motor_t *m = &s_m[j];
    if (!m->online || !m->ready) return;

    uint8_t d[2];
    if (jread(j, DXL_REG_VOLTAGE, 2, d) != 0) return;   // el fallo de comunicacion ya se cuenta
    int volt = d[0];
    int temp = d[1];

    if (m->err_seen == 0) {
        m->err_reported = 0;
        fault_clear(j, ACT_FAULT_HW_ERROR, "sin errores reportados");
    }

    if (volt < VOLT_MIN_DV) {
        fault_raise(j, ACT_FAULT_VOLT_LOW, "voltaje bajo %.1f V (minimo %.1f V)", volt / 10.0, VOLT_MIN_DV / 10.0);
    } else {
        fault_clear(j, ACT_FAULT_VOLT_LOW, "voltaje normal");
    }
    if (volt > VOLT_MAX_DV) {
        fault_raise(j, ACT_FAULT_VOLT_HIGH, "voltaje alto %.1f V (maximo %.1f V)", volt / 10.0, VOLT_MAX_DV / 10.0);
    } else {
        fault_clear(j, ACT_FAULT_VOLT_HIGH, "voltaje normal");
    }

    if (temp >= TEMP_CUT_C && !m->torque_cut) {
        jwrite16(j, DXL_REG_MOVING_SPEED, 0);
        jwrite8(j, DXL_REG_TORQUE_EN, 0);
        m->torque_cut = true;
        fault_raise(j, ACT_FAULT_OVERHEAT, "%d C (limite %d C): torque cortado hasta bajar de %d C",
                    temp, TEMP_CUT_C, TEMP_RESUME_C);
        if (j == JOINT_ELBOW) printf("# AVISO: el brazo queda SIN retencion (codo sin torque)\n");
    } else if (!m->torque_cut) {
        if (temp >= TEMP_WARN_C) {
            fault_raise(j, ACT_FAULT_TEMP_WARN, "temperatura alta: %d C", temp);
        } else if (temp < TEMP_WARN_C - 3) {
            fault_clear(j, ACT_FAULT_TEMP_WARN, "temperatura normal");
        }
    }

    if (m->torque_cut && temp <= TEMP_RESUME_C) {
        m->torque_cut = false;
        fault_clear(j, ACT_FAULT_OVERHEAT, "temperatura normal, se reactiva el torque");
        config_joint(j);
        return;
    }

    // El motor puede apagar su torque solo (shutdown por sobrecarga/sobretemperatura)
    uint8_t tq;
    if (!m->torque_cut && jread(j, DXL_REG_TORQUE_EN, 1, &tq) == 0 && tq == 0) {
        m->ready = false;
        m->next_recover_ms = now_ms() + RECOVER_PERIOD_MS;
        fault_raise(j, ACT_FAULT_CONFIG, "el motor desactivo su torque (shutdown por error); se reintenta configurar");
    }
}

static void recovery_tick(int64_t now)
{
    for (int j = 0; j < JOINT_COUNT; j++) {
        motor_t *m = &s_m[j];
        if (m->torque_cut || now < m->next_recover_ms) continue;

        if (!m->online) {
            m->next_recover_ms = now + RECOVER_PERIOD_MS;
            uint8_t err;
            if (txrx(m->id, DXL_INST_PING, NULL, 0, 0, &err, NULL) == 0) {
                m->online = true;
                m->comm_fails = 0;
                fault_clear((joint_t)j, ACT_FAULT_COMM, "el motor responde de nuevo");
                config_joint((joint_t)j);
            }
        } else if (!m->ready) {
            m->next_recover_ms = now + RECOVER_PERIOD_MS;
            config_joint((joint_t)j);
        }
    }
}

// ---------------------------------------------------------------------------
// Prueba de identificacion (MOTOR_ID_TEST_MODE): corre dentro de la tarea de motores
// ---------------------------------------------------------------------------
static volatile bool s_idtest_busy;

// Espera atendiendo el lazo del codo (timeout de movimiento y retencion)
static void idtest_wait(int ms)
{
    int64_t end = now_ms() + ms;
    while (now_ms() < end) {
        vTaskDelay(pdMS_TO_TICKS(20));
        elbow_tick(now_ms());
    }
}

// Mueve el motor ID_TEST_STEPS ventanas en un sentido, lo para e informa del cambio de posicion
static void idtest_phase(joint_t j, intent_cmd_t cmd, const char *orden, const char *signo_cfg)
{
    uint16_t p0, p1;
    if (jread16(j, DXL_REG_PRESENT_POS, &p0) != 0) {
        printf("#   %s: no se pudo leer la posicion antes de mover\n", orden);
        return;
    }
    for (int k = 0; k < ID_TEST_STEPS; k++) {
        apply_step(j, cmd);
        idtest_wait(100);
    }
    apply_step(j, INTENT_CMD_NONE);                 // el codo suelta y retiene
    idtest_wait(ELBOW_SETTLE_MS + 400);
    if (jread16(j, DXL_REG_PRESENT_POS, &p1) != 0) {
        printf("#   %s: no se pudo leer la posicion despues de mover\n", orden);
        return;
    }

    int d = (int)p1 - (int)p0;
    printf("#   %-24s posicion %4u -> %4u (cambio %+d)  ", orden, p0, p1, d);

    if (j == JOINT_ELBOW && (pos_near_deadzone(p0) || pos_near_deadzone(p1))) {
        printf("=> NO CONCLUYENTE: lectura cerca de la zona muerta (0/1023). Repite la prueba\n");
    } else if (abs(d) < 5) {
        printf("=> NO SE MOVIO. Revisa ID, cableado, alimentacion, limite o tope fisico\n");
    } else {
        int esperado = (cmd == INTENT_CMD_MOVE_POS ? +1 : -1) * s_sign[j];
        if ((d > 0) == (esperado > 0)) {
            printf("=> se movio y la posicion cambia como indica %s\n", signo_cfg);
        } else {
            printf("=> se movio al reves de lo que indica %s (si es lo contrario de lo que quieres, cambia el signo)\n",
                   signo_cfg);
        }
    }
}

static void idtest_run(joint_t j)
{
    static const char *const signos[JOINT_COUNT] = { "ELBOW_DIR_SIGN", "WRIST_DIR_SIGN", "GRIP_DIR_SIGN" };
    motor_t *m = &s_m[j];

    printf("# ============ TEST %s (motor ID %u) ============\n", m->name, m->id);
    if (!usable(j)) {
        printf("# %s no disponible (banderas de fallo 0x%02X): no responde o no esta configurado\n",
               m->name, (unsigned)m->faults);
        return;
    }
    uint16_t modelo = 0;
    uint8_t vt[2] = {0, 0};
    if (jread16(j, DXL_REG_MODEL, &modelo) == 0 && jread(j, DXL_REG_VOLTAGE, 2, vt) == 0) {
        printf("# Modelo %u (AX-12A = 12) | %.1f V | %u C\n", modelo, vt[0] / 10.0, vt[1]);
    }

    printf("# 1) Vibracion de identificacion: mira / toca cual pieza vibra AHORA\n");
    do_buzz(j);
    idtest_wait(800);

    printf("# 2) Movimiento corto en cada sentido (%d ventanas de 100 ms)\n", ID_TEST_STEPS);
    idtest_phase(j, INTENT_CMD_MOVE_POS, "orden BICEPS (MOVE_POS)", signos[j]);
    idtest_wait(500);
    idtest_phase(j, INTENT_CMD_MOVE_NEG, "orden TRICEPS (MOVE_NEG)", signos[j]);

    printf("# Anota: que pieza se movio y hacia donde con BICEPS? Si ese sentido no es el que\n"
           "# quieres para el biceps, invierte %s en motors_config.h\n", signos[j]);
    printf("# ---- fin TEST %s ----\n", m->name);
}

// ---------------------------------------------------------------------------
// Posicion absoluta (muneca y pinza): la usa el SHOW
// ---------------------------------------------------------------------------
static void do_goto(joint_t j, uint16_t pos)
{
    if (j == JOINT_ELBOW) {
        printf("# AVISO: el CODO no admite posicion absoluta (modo continuo)\n");
        return;
    }
    if (!usable(j)) {
        printf("# AVISO: %s no disponible (banderas de fallo 0x%02X), no se mueve\n", s_m[j].name,
               (unsigned)s_m[j].faults);
        return;
    }
    uint16_t next = clamp_u16(pos, s_pmin[j], s_pmax[j]);
    if (next != pos) {
        printf("# AVISO: %s objetivo %u fuera de limites [%u..%u], se recorta a %u\n", s_m[j].name,
               pos, s_pmin[j], s_pmax[j], next);
    }
    if (jwrite16(j, DXL_REG_GOAL_POS, next) == 0) s_goal[j] = next;
}

// ---------------------------------------------------------------------------
// Calibracion MOTORIZADA de muneca o pinza (MODE_CALIB con CALIB_JOG_JOINT = 1 o 2).
// El motor mueve la pinza despacio hacia un lado; al llegar al tope pulsas el boton
// para marcarlo y entonces va hacia el otro lado; pulsas de nuevo y te imprime los limites.
// La meta siempre va solo unas unidades por delante de la posicion real, asi que si
// se atasca no sigue empujando: se detiene y espera tu boton. No retorna.
// ---------------------------------------------------------------------------
static volatile bool s_free_mark;

static void jog_run(joint_t j)
{
    const char *nombre = s_m[j].name;
    const char *pre = (j == JOINT_WRIST) ? "WRIST" : "GRIP";
    int dir = CALIB_JOG_DIR_INICIAL;
    int marca[2] = { -1, -1 };
    int n_marcas = 0;
    bool atascada = false;
    int quieta_ciclos = 0;
    int ref_pos = -1;
    int64_t next_jog = 0, next_print = 0;

    printf("# JOG: %s se movera SOLA, despacio. Sujeta el brazo. Pulsa el boton al llegar a cada tope\n", nombre);
    jwrite16(j, DXL_REG_TORQUE_LIMIT, CALIB_JOG_TORQUE);
    jwrite16(j, DXL_REG_MOVING_SPEED, CALIB_JOG_SPEED);

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        int64_t now = now_ms();
        if (!CALIB_FREE_ELBOW) elbow_tick(now);          // el codo sigue reteniendo

        uint16_t p = 0;
        bool ok = (jread16(j, DXL_REG_PRESENT_POS, &p) == 0);

        if (s_free_mark) {
            s_free_mark = false;
            if (!ok) {
                printf("# JOG: sin lectura de posicion, repite la pulsacion\n");
            } else if (n_marcas >= 2) {                   // tercera pulsacion: empezar de nuevo
                n_marcas = 0; marca[0] = marca[1] = -1;
                dir = CALIB_JOG_DIR_INICIAL; atascada = false; quieta_ciclos = 0; ref_pos = -1;
                printf("# JOG: reiniciado\n");
            } else {
                marca[n_marcas++] = p;
                printf("# JOG: MARCA %d = %u\n", n_marcas, p);
                if (n_marcas == 1) {
                    dir = -dir; atascada = false; quieta_ciclos = 0; ref_pos = -1;
                    printf("# JOG: ahora va hacia el otro lado. Pulsa el boton en el otro tope\n");
                } else {
                    int lo = marca[0] < marca[1] ? marca[0] : marca[1];
                    int hi = marca[0] < marca[1] ? marca[1] : marca[0];
                    int m1 = marca[0] + (marca[0] < marca[1] ? CALIB_MARGIN_UNITS : -CALIB_MARGIN_UNITS);
                    int m2 = marca[1] + (marca[1] < marca[0] ? CALIB_MARGIN_UNITS : -CALIB_MARGIN_UNITS);
                    printf("# ===== %s medido %d..%d (margen %d) =====\n", nombre, lo, hi, CALIB_MARGIN_UNITS);
                    if (hi - lo > 2 * CALIB_MARGIN_UNITS) {
                        printf("# #define %s_POS_MIN %d   #define %s_POS_MAX %d\n",
                               pre, lo + CALIB_MARGIN_UNITS, pre, hi - CALIB_MARGIN_UNITS);
                        printf("# Extremo de la MARCA 1 (%d) y de la MARCA 2 (%d) (con margen). "
                               "Pulsa otra vez para repetir\n", m1, m2);
                    } else {
                        printf("# Rango demasiado corto: repite (pulsa de nuevo) y marca ambos topes\n");
                    }
                }
            }
        }

        if (n_marcas >= 2 || !ok) {
            if (ok) jwrite16(j, DXL_REG_GOAL_POS, p);     // terminado: se queda donde esta
        } else if (now >= next_jog) {
            next_jog = now + 100;
            // atasco: la posicion casi no cambia durante ~1 s
            if (ref_pos < 0 || abs((int)p - ref_pos) > 3) { ref_pos = p; quieta_ciclos = 0; atascada = false; }
            else if (++quieta_ciclos >= 10 && !atascada) {
                atascada = true;
                printf("# JOG: sin avance en %u (tope, o falta fuerza: sube CALIB_JOG_TORQUE). Pulsa el boton para marcarlo\n", p);
            }
            int goal = atascada ? (int)p : (int)p + dir * CALIB_JOG_LEAD;
            if (goal < 0) goal = 0;
            if (goal > 1023) goal = 1023;
            jwrite16(j, DXL_REG_GOAL_POS, (uint16_t)goal);
        }

        if (now >= next_print) {
            next_print = now + 250;
            printf("# JOG %s pos=%d dir=%+d marcas=%d%s\n", nombre, ok ? (int)p : -1, dir, n_marcas,
                   atascada ? " (detenida)" : "");
        }
    }
}

// ---------------------------------------------------------------------------
// Calibracion de limites (MODE_CALIB): suelta muneca y pinza, imprime su posicion
// y recuerda el minimo/maximo que alcanzas moviendolas a mano. No retorna.
// ---------------------------------------------------------------------------
static void free_run(void)
{
#if CALIB_JOG_JOINT == 1
    jog_run(JOINT_WRIST);                                // no retorna
#elif CALIB_JOG_JOINT == 2
    jog_run(JOINT_GRIPPER);                              // no retorna
#endif
    printf("# CALIB: muneca y pinza SIN torque. Muevelas a mano hasta cada tope.\n"
           "# CALIB: pulsa el boton para FIJAR la lectura (imprime los limites sugeridos) y reiniciar min/max\n");

    for (int j = 0; j < JOINT_COUNT; j++) {
        if (j == JOINT_ELBOW && !CALIB_FREE_ELBOW) continue;     // el codo sigue reteniendo
        if (!s_m[j].online) continue;
        if (j == JOINT_ELBOW) jwrite16((joint_t)j, DXL_REG_MOVING_SPEED, 0);
        jwrite8((joint_t)j, DXL_REG_TORQUE_EN, 0);
    }

    int pos[JOINT_COUNT], mn[JOINT_COUNT], mx[JOINT_COUNT];
    for (int j = 0; j < JOINT_COUNT; j++) { pos[j] = -1; mn[j] = 9999; mx[j] = -1; }
    int64_t next_print = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        int64_t now = now_ms();
        if (!CALIB_FREE_ELBOW) elbow_tick(now);

        for (int j = 0; j < JOINT_COUNT; j++) {
            uint16_t p;
            if (jread16((joint_t)j, DXL_REG_PRESENT_POS, &p) == 0) {
                pos[j] = p;
                if (p < mn[j]) mn[j] = p;
                if (p > mx[j]) mx[j] = p;
            } else {
                pos[j] = -1;
            }
        }

        if (s_free_mark) {
            s_free_mark = false;
            printf("# ===== FIJADO (margen %d) =====\n", CALIB_MARGIN_UNITS);
            for (int j = JOINT_WRIST; j < JOINT_COUNT; j++) {
                const char *pre = (j == JOINT_WRIST) ? "WRIST" : "GRIP";
                if (mx[j] - mn[j] > 2 * CALIB_MARGIN_UNITS) {
                    printf("# %s medido %d..%d  ->  #define %s_POS_MIN %d   #define %s_POS_MAX %d\n",
                           s_m[j].name, mn[j], mx[j], pre, mn[j] + CALIB_MARGIN_UNITS,
                           pre, mx[j] - CALIB_MARGIN_UNITS);
                } else {
                    printf("# %s: rango medido %d..%d es muy corto (o sin lecturas): muevela hasta ambos topes\n",
                           s_m[j].name, mn[j], mx[j]);
                }
                mn[j] = 9999;
                mx[j] = -1;
            }
        }

        if (now >= next_print) {
            next_print = now + 250;
            printf("# POS  CODO %4d | MUNECA %4d [%4d..%4d] | PINZA %4d [%4d..%4d]\n",
                   pos[JOINT_ELBOW],
                   pos[JOINT_WRIST], mn[JOINT_WRIST], mx[JOINT_WRIST],
                   pos[JOINT_GRIPPER], mn[JOINT_GRIPPER], mx[JOINT_GRIPPER]);
        }
    }
}

// ---------------------------------------------------------------------------
// Tarea de motores
// ---------------------------------------------------------------------------
static void act_task(void *arg)
{
    (void)arg;
    int64_t next_health = now_ms() + HEALTH_PERIOD_MS;
    int health_j = 0;
    act_msg_t m, pend = {0};
    bool pending = false;

    for (;;) {
        if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(ELBOW_HOLD_PERIOD_MS)) == pdTRUE) {
            do {
                switch (m.type) {
                case MSG_STEP:                       // solo cuenta la ultima orden de la rafaga
                    pend = m;
                    pending = true;
                    break;
                case MSG_BUZZ:
                    pending = false;                 // orden vieja de otra articulacion: descartar
                    do_buzz(m.joint);
                    break;
                case MSG_STOP:
                    pending = false;
                    elbow_command(INTENT_CMD_NONE, now_ms());
                    break;
                case MSG_IDTEST:
                    pending = false;
                    idtest_run(m.joint);
                    s_idtest_busy = false;
                    break;
                case MSG_GOTO:
                    if (pending) {                   // no perder una orden de codo (p. ej. soltar) pendiente
                        apply_step(pend.joint, pend.cmd);
                        pending = false;
                    }
                    do_goto(m.joint, m.pos);
                    break;
                case MSG_FREE:
                    pending = false;
                    free_run();                      // no retorna
                    break;
                }
            } while (xQueueReceive(s_queue, &m, 0) == pdTRUE);
            if (pending) {
                apply_step(pend.joint, pend.cmd);
                pending = false;
            }
        }

        int64_t now = now_ms();
        elbow_tick(now);
        recovery_tick(now);
        if (now >= next_health) {
            next_health = now + HEALTH_PERIOD_MS;
            health_check((joint_t)health_j);
            health_j = (health_j + 1) % JOINT_COUNT;
        }
    }
}

// ---------------------------------------------------------------------------
// API publica
// ---------------------------------------------------------------------------
esp_err_t actuators_init(void)
{
    const uart_config_t cfg = {
        .baud_rate = DXL_BAUDRATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t e;
    if ((e = uart_driver_install(DXL_UART_NUM, 256, 0, 0, NULL, 0)) != ESP_OK) return e;
    if ((e = uart_param_config(DXL_UART_NUM, &cfg)) != ESP_OK) return e;
    if ((e = uart_set_pin(DXL_UART_NUM, PIN_DXL_TX, PIN_DXL_RX, PIN_DXL_DIR,
                          UART_PIN_NO_CHANGE)) != ESP_OK) return e;
    // RTS = Tx_Enable (alto mientras transmite)
    if ((e = uart_set_mode(DXL_UART_NUM, UART_MODE_RS485_HALF_DUPLEX)) != ESP_OK) return e;

    vTaskDelay(pdMS_TO_TICKS(50));

    printf("# Motores @ %d bps (TX=%d RX=%d DIR=%d)\n", DXL_BAUDRATE,
           (int)PIN_DXL_TX, (int)PIN_DXL_RX, (int)PIN_DXL_DIR);

    int ok_count = 0;
    for (int j = 0; j < JOINT_COUNT; j++) {
        motor_t *m = &s_m[j];
        uint8_t err;
        m->faults = 0;
        m->online = (txrx(m->id, DXL_INST_PING, NULL, 0, 0, &err, NULL) == 0);
        if (!m->online) {
            m->next_recover_ms = now_ms() + RECOVER_PERIOD_MS;
            fault_raise((joint_t)j, ACT_FAULT_COMM,
                        "no responde al ping. Revisar ID, baudrate (%d), cableado y alimentacion", DXL_BAUDRATE);
            continue;
        }

        uint16_t model = 0;
        uint8_t vt[2] = {0, 0};
        jread16((joint_t)j, DXL_REG_MODEL, &model);
        jread((joint_t)j, DXL_REG_VOLTAGE, 2, vt);
        if (model != 12) {
            printf("# AVISO %s (ID %u): modelo %u (se esperaba 12 = AX-12A)\n", m->name, m->id, model);
        }
        if (config_joint((joint_t)j)) {
            ok_count++;
            printf("# OK %s (ID %u): modelo %u | %.1f V | %u C\n", m->name, m->id, model, vt[0] / 10.0, vt[1]);
        }
    }
    printf("# Motores operativos: %d de %d\n", ok_count, JOINT_COUNT);

    s_queue = xQueueCreate(8, sizeof(act_msg_t));
    if (!s_queue) return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCore(act_task, "act_task", ACT_TASK_STACK, NULL,
                                ACT_TASK_PRIO, NULL, ACT_TASK_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void post(msg_type_t type, joint_t joint, intent_cmd_t cmd)
{
    if (!s_queue) return;
    act_msg_t m = { .type = type, .joint = joint, .cmd = cmd };
    if (xQueueSend(s_queue, &m, 0) != pdTRUE) {
        // Cola llena: la tarea de motores no da abasto (se descarta la orden)
        static int64_t last_warn;
        int64_t now = now_ms();
        if (now - last_warn > 2000) {
            last_warn = now;
            printf("# AVISO: cola de motores llena, orden descartada\n");
        }
    }
}

void actuators_goto(joint_t joint, uint16_t pos)
{
    if (!s_queue) return;
    act_msg_t m = { .type = MSG_GOTO, .joint = joint, .cmd = INTENT_CMD_NONE, .pos = pos };
    if (xQueueSend(s_queue, &m, pdMS_TO_TICKS(100)) != pdTRUE) {
        printf("# AVISO: cola de motores llena, actuators_goto descartado\n");
    }
}

void actuators_free_start(void)                       { post(MSG_FREE, JOINT_ELBOW, INTENT_CMD_NONE); }
void actuators_free_mark(void)                        { s_free_mark = true; }

void actuators_stop_all(void)                         { post(MSG_STOP, JOINT_ELBOW, INTENT_CMD_NONE); }
void actuators_buzz_joint(joint_t joint)              { post(MSG_BUZZ, joint, INTENT_CMD_NONE); }
void actuators_step(joint_t joint, intent_cmd_t cmd)  { post(MSG_STEP, joint, cmd); }

void actuators_id_test(joint_t joint)
{
    if (!s_queue) return;
    s_idtest_busy = true;
    act_msg_t m = { .type = MSG_IDTEST, .joint = joint, .cmd = INTENT_CMD_NONE };
    if (xQueueSend(s_queue, &m, pdMS_TO_TICKS(500)) != pdTRUE) {
        s_idtest_busy = false;
        printf("# AVISO: no se pudo encolar la prueba de identificacion\n");
        return;
    }
    for (int i = 0; s_idtest_busy && i < 600; i++) vTaskDelay(pdMS_TO_TICKS(50));   // max 30 s
}

uint32_t actuators_faults(joint_t joint)
{
    return (joint < JOINT_COUNT) ? s_m[joint].faults : 0;
}

bool actuators_all_ok(void)
{
    for (int j = 0; j < JOINT_COUNT; j++) {
        if (s_m[j].faults) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Prueba de banco (sin EMG)
// ---------------------------------------------------------------------------
void actuators_bench(void)
{
    static const char *const nombres[JOINT_COUNT] = { "CODO", "MUNECA", "PINZA" };
    printf("# BANCO: prueba de motores sin EMG. Sujeta el brazo; empieza en 3 s\n");
    vTaskDelay(pdMS_TO_TICKS(3000));

    for (int j = 0; j < JOINT_COUNT; j++) {
        joint_t joint = (joint_t)j;
        if (MOTOR_BENCH_ONLY >= 0 && j != MOTOR_BENCH_ONLY) continue;
        printf("# BANCO %s: vibracion de seleccion\n", nombres[j]);
        actuators_buzz_joint(joint);
        vTaskDelay(pdMS_TO_TICKS(800));

        for (int fase = 0; fase < 4; fase++) {
            static const char *const txt[4] = {
                "orden BICEPS (MOVE_POS)", "reposo (el codo debe RETENER)",
                "orden TRICEPS (MOVE_NEG)", "reposo (el codo debe RETENER)"
            };
            static const intent_cmd_t cmds[4] = {
                INTENT_CMD_MOVE_POS, INTENT_CMD_NONE, INTENT_CMD_MOVE_NEG, INTENT_CMD_NONE
            };
            printf("# BANCO %s: %s\n", nombres[j], txt[fase]);
            for (int k = 0; k < BENCH_MOVE_STEPS; k++) {
                actuators_step(joint, cmds[fase]);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
    }
    printf("# BANCO: terminado. Fallos: %s\n", actuators_all_ok() ? "ninguno" : "HAY FALLOS (ver lineas # FALLO)");
}
