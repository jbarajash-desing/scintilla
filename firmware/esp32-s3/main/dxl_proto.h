#pragma once
#include <stddef.h>
#include <stdint.h>

#define DXL_INST_PING  0x01
#define DXL_INST_READ  0x02
#define DXL_INST_WRITE 0x03
#define DXL_INST_SYNC_WRITE 0x83

// Registros del AX-12A (protocolo 1.0)
#define DXL_REG_MODEL         0
#define DXL_REG_ID            3
#define DXL_REG_CW_LIMIT      6
#define DXL_REG_CCW_LIMIT     8
#define DXL_REG_TORQUE_EN     24
#define DXL_REG_GOAL_POS      30
#define DXL_REG_MOVING_SPEED  32
#define DXL_REG_TORQUE_LIMIT  34
#define DXL_REG_PRESENT_POS   36
#define DXL_REG_PRESENT_SPEED 38
#define DXL_REG_PRESENT_LOAD  40
#define DXL_REG_VOLTAGE       42
#define DXL_REG_TEMPERATURE   43

// Arma un paquete de instruccion. Devuelve su longitud total (n + 6).
size_t dxl_build_packet(uint8_t *out, uint8_t id, uint8_t instr,
                        const uint8_t *params, size_t n);

// Valida un paquete de estado. Devuelve 0 si es correcto,
// -2 si esta incompleto, -3 si falla el checksum o la cabecera.
int dxl_parse_status(const uint8_t *buf, size_t len, uint8_t *id, uint8_t *err,
                     const uint8_t **params, size_t *n);
