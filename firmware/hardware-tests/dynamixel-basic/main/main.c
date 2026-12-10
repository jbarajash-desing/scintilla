// Prueba de uno o varios Dynamixel AX-12A con la ESP32-S3.
// Motores SIN carga y sujetos sobre la mesa. Ajustes en test_config.h.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "dxl_proto.h"
#include "test_config.h"

#define N_MOTORES (sizeof(MOTORES) / sizeof(MOTORES[0]))

static void bus_init(void)
{
    const uart_config_t cfg = {
        .baud_rate = DXL_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(DXL_UART, 256, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(DXL_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(DXL_UART, PIN_DXL_TX, PIN_DXL_RX,
                                 PIN_DXL_DIR, UART_PIN_NO_CHANGE));
    // RTS = alto mientras transmite = Tx_Enable alto
    ESP_ERROR_CHECK(uart_set_mode(DXL_UART, UART_MODE_RS485_HALF_DUPLEX));
}

// Un intento. 0 = ok, -1 = sin respuesta, -2/-3 = paquete invalido,
// -4 = respondio otro ID. Con id = 0xFE (difusion) acepta cualquier ID.
static int txrx_once(uint8_t id, uint8_t instr, const uint8_t *p, size_t n,
                     size_t resp_n, uint8_t *err, uint8_t *out, uint8_t *rid_out)
{
    uint8_t tx[24], rx[24];
    size_t len = dxl_build_packet(tx, id, instr, p, n);
    uart_flush_input(DXL_UART);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));

    size_t esperado = 6 + resp_n;
    int got = uart_read_bytes(DXL_UART, rx, esperado, pdMS_TO_TICKS(TIMEOUT_MS));
    if (got < (int)esperado) return -1;

    uint8_t rid;
    const uint8_t *rp;
    size_t rn;
    int r = dxl_parse_status(rx, got, &rid, err, &rp, &rn);
    if (r) return r;
    if (id != 0xFE && rid != id) return -4;
    if (rid_out) *rid_out = rid;
    if (out && rn) memcpy(out, rp, rn);
    return 0;
}

// Hasta 3 intentos: en el bus real hay lecturas fallidas ocasionales.
static int txrx(uint8_t id, uint8_t instr, const uint8_t *p, size_t n,
                size_t resp_n, uint8_t *err, uint8_t *out)
{
    int r = -1;
    for (int i = 0; i < 3 && r != 0; i++)
        r = txrx_once(id, instr, p, n, resp_n, err, out, NULL);
    return r;
}

static int ping(uint8_t id)
{
    uint8_t err;
    return txrx(id, DXL_INST_PING, NULL, 0, 0, &err, NULL);
}

static int read16(uint8_t id, uint8_t reg, uint16_t *v)
{
    uint8_t p[2] = { reg, 2 }, d[2], err;
    int r = txrx(id, DXL_INST_READ, p, 2, 2, &err, d);
    if (r == 0) *v = d[0] | (d[1] << 8);
    return r;
}

static int read8(uint8_t id, uint8_t reg, uint8_t *v)
{
    uint8_t p[2] = { reg, 1 }, err;
    return txrx(id, DXL_INST_READ, p, 2, 1, &err, v);
}

static void write8(uint8_t id, uint8_t reg, uint8_t v)
{
    uint8_t p[2] = { reg, v }, err = 0;
    int r = txrx(id, DXL_INST_WRITE, p, 2, 0, &err, NULL);
    if (r || err) printf("  ! escritura reg %u fallo (r=%d, err=0x%02X)\n", reg, r, err);
}

static void write16(uint8_t id, uint8_t reg, uint16_t v)
{
    uint8_t p[3] = { reg, v & 0xFF, v >> 8 }, err = 0;
    int r = txrx(id, DXL_INST_WRITE, p, 3, 0, &err, NULL);
    if (r || err) printf("  ! escritura reg %u fallo (r=%d, err=0x%02X)\n", reg, r, err);
}

// velocidad y carga: bits 0-9 magnitud, bit 10 sentido (1 = CW)
static int con_signo(uint16_t v) { return (v & 0x400) ? -(int)(v & 0x3FF) : (int)(v & 0x3FF); }

static void monitor(uint8_t id, int ms)
{
    for (int t = 0; t < ms; t += 100) {
        uint16_t pos = 0, vel = 0, carga = 0;
        int r1 = read16(id, DXL_REG_PRESENT_POS, &pos);
        int r2 = read16(id, DXL_REG_PRESENT_SPEED, &vel);
        int r3 = read16(id, DXL_REG_PRESENT_LOAD, &carga);
        if (r1 || r2 || r3) printf("  lectura fallida (%d,%d,%d)\n", r1, r2, r3);
        else printf("  pos=%4u (%.1f deg)  vel=%5d  carga=%5d\n",
                    pos, pos * 300.0 / 1023.0, con_signo(vel), con_signo(carga));
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void cambiar_id(void)
{
    printf("Cambio de ID: debe haber UN SOLO motor conectado.\n");
    printf("Buscando IDs 1-253 (unos 5 s)...\n");
    int encontrados = 0;
    uint8_t actual = 0;
    for (int i = 1; i <= 253; i++) {
        uint8_t err;
        if (txrx_once((uint8_t)i, DXL_INST_PING, NULL, 0, 0, &err, NULL, NULL) == 0) {
            printf("  responde el ID %d\n", i);
            actual = (uint8_t)i;
            encontrados++;
        }
    }
    if (encontrados != 1) {
        printf("Se necesita exactamente un motor (encontrados: %d). "
               "Revisar conexiones, pines y alimentacion.\n", encontrados);
        return;
    }
    if (actual == CAMBIAR_ID_A) { printf("Ya tiene el ID %u.\n", actual); return; }
    printf("Motor con ID %u -> nuevo ID %u\n", actual, CAMBIAR_ID_A);
    uint8_t p[2] = { DXL_REG_ID, CAMBIAR_ID_A }, e2;
    txrx_once(actual, DXL_INST_WRITE, p, 2, 0, &e2, NULL, NULL);   // respuesta ignorada
    vTaskDelay(pdMS_TO_TICKS(100));
    if (ping(CAMBIAR_ID_A) == 0) printf("OK: ahora responde como ID %u. Rotularlo y desconectarlo.\n", CAMBIAR_ID_A);
    else printf("No responde con el nuevo ID. Revisar.\n");
}

static void modo_posicion(uint8_t id)
{
    write16(id, DXL_REG_CW_LIMIT, 0);
    write16(id, DXL_REG_CCW_LIMIT, 1023);
}

static void barrido_velocidad(uint8_t id)
{
    static const uint16_t ordenes[] = { 100, 200, 400, 700, 1023 };
    printf("\n[Barrido ID %u] orden -> velocidad medida (sin carga)\n", id);
    write16(id, DXL_REG_CW_LIMIT, 0);          // modo continuo
    write16(id, DXL_REG_CCW_LIMIT, 0);
    write16(id, DXL_REG_TORQUE_LIMIT, TORQUE_WHEEL);
    write8(id, DXL_REG_TORQUE_EN, 1);
    for (size_t i = 0; i < sizeof(ordenes) / sizeof(ordenes[0]); i++) {
        uint16_t p = 512;
        read16(id, DXL_REG_PRESENT_POS, &p);
        uint16_t dir = (p < 512) ? 0 : 0x400;   // hacia donde hay mas recorrido
        write16(id, DXL_REG_MOVING_SPEED, ordenes[i] | dir);
        vTaskDelay(pdMS_TO_TICKS(250));
        int suma = 0, n = 0;
        for (int k = 0; k < 3; k++) {
            uint16_t v;
            if (read16(id, DXL_REG_PRESENT_SPEED, &v) == 0) { suma += abs(con_signo(v)); n++; }
            vTaskDelay(pdMS_TO_TICKS(60));
        }
        write16(id, DXL_REG_MOVING_SPEED, 0);
        vTaskDelay(pdMS_TO_TICKS(200));
        write16(id, DXL_REG_MOVING_SPEED, ordenes[i] | (dir ^ 0x400));   // volver
        vTaskDelay(pdMS_TO_TICKS(500));
        write16(id, DXL_REG_MOVING_SPEED, 0);
        vTaskDelay(pdMS_TO_TICKS(200));
        printf("  orden %4u -> %.1f rpm\n", ordenes[i], n ? suma / (double)n * 0.111 : -1.0);
    }
    write8(id, DXL_REG_TORQUE_EN, 0);
    modo_posicion(id);
}

static void prueba_posicion(uint8_t id)
{
    printf("\n[Posicion ID %u] +/- %.0f grados\n", id, STEP_UNITS * 300.0 / 1023.0);
    modo_posicion(id);
    write16(id, DXL_REG_TORQUE_LIMIT, TORQUE_LIMIT);
    write16(id, DXL_REG_MOVING_SPEED, SPEED_JOINT);
    uint16_t p0 = 512;
    read16(id, DXL_REG_PRESENT_POS, &p0);
    uint16_t meta = (p0 + STEP_UNITS <= 1023) ? p0 + STEP_UNITS : p0 - STEP_UNITS;
    write8(id, DXL_REG_TORQUE_EN, 1);
    write16(id, DXL_REG_GOAL_POS, meta);
    monitor(id, 1500);
    write16(id, DXL_REG_GOAL_POS, p0);
    monitor(id, 1500);
    write8(id, DXL_REG_TORQUE_EN, 0);
}

static void prueba_continuo(uint8_t id)
{
    printf("\n[Continuo ID %u]\n", id);
    write16(id, DXL_REG_CW_LIMIT, 0);
    write16(id, DXL_REG_CCW_LIMIT, 0);
    write8(id, DXL_REG_TORQUE_EN, 1);
    write16(id, DXL_REG_MOVING_SPEED, SPEED_WHEEL);
    monitor(id, 3000);
    write16(id, DXL_REG_MOVING_SPEED, 0);
    vTaskDelay(pdMS_TO_TICKS(500));
    write16(id, DXL_REG_MOVING_SPEED, SPEED_WHEEL | 0x400);
    monitor(id, 3000);
    write16(id, DXL_REG_MOVING_SPEED, 0);
    write8(id, DXL_REG_TORQUE_EN, 0);
    modo_posicion(id);
}

// Una sola trama para todos los motores (Sync Write, sin respuesta).
static void sync_write16(uint8_t reg, const uint8_t *ids, const uint16_t *vals, size_t n)
{
    uint8_t p[2 + 4 * 3], tx[2 + 4 * 3 + 6];
    if (n > 4) n = 4;
    size_t k = 0;
    p[k++] = reg;
    p[k++] = 2;
    for (size_t i = 0; i < n; i++) {
        p[k++] = ids[i];
        p[k++] = vals[i] & 0xFF;
        p[k++] = vals[i] >> 8;
    }
    size_t len = dxl_build_packet(tx, 0xFE, DXL_INST_SYNC_WRITE, p, k);
    uart_flush_input(DXL_UART);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));
}

static void monitor_multi(int ms)
{
    for (int t = 0; t < ms; t += 100) {
        printf("  ");
        uint8_t vmin = 255;
        for (size_t i = 0; i < N_MOTORES; i++) {
            uint16_t pos;
            uint8_t v;
            if (read16(MOTORES[i], DXL_REG_PRESENT_POS, &pos) == 0) printf("ID%u pos=%4u  ", MOTORES[i], pos);
            else printf("ID%u pos=---   ", MOTORES[i]);
            if (read8(MOTORES[i], DXL_REG_VOLTAGE, &v) == 0 && v < vmin) vmin = v;
        }
        if (vmin == 255) printf("| V=---\n"); else printf("| V min=%.1f\n", vmin / 10.0);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void prueba_simultanea(void)
{
    printf("\n[Simultaneo] %u motores a la vez\n", (unsigned)N_MOTORES);
    uint16_t p0[4] = {0}, meta[4] = {0};
    for (size_t i = 0; i < N_MOTORES && i < 4; i++) {
        uint8_t id = MOTORES[i];
        modo_posicion(id);
        write16(id, DXL_REG_TORQUE_LIMIT, TORQUE_LIMIT);
        write16(id, DXL_REG_MOVING_SPEED, SPEED_JOINT);
        p0[i] = 512;
        read16(id, DXL_REG_PRESENT_POS, &p0[i]);
        meta[i] = (p0[i] + STEP_UNITS <= 1023) ? p0[i] + STEP_UNITS : p0[i] - STEP_UNITS;
        write8(id, DXL_REG_TORQUE_EN, 1);
    }
    sync_write16(DXL_REG_GOAL_POS, MOTORES, meta, N_MOTORES);
    monitor_multi(1500);
    sync_write16(DXL_REG_GOAL_POS, MOTORES, p0, N_MOTORES);
    monitor_multi(1500);
    for (size_t i = 0; i < N_MOTORES; i++) write8(MOTORES[i], DXL_REG_TORQUE_EN, 0);
}

void app_main(void)
{
    bus_init();
    printf("\n=== Prueba Dynamixel AX-12A ===\n");
    printf("Motores sin carga y sujetos. Comienza en 5 s...\n");
    vTaskDelay(pdMS_TO_TICKS(5000));

    if (CAMBIAR_ID_A) { cambiar_id(); return; }

    // 1. Escaneo
    printf("Escaneo de IDs 1-10:");
    for (uint8_t id = 1; id <= 10; id++)
        if (ping(id) == 0) printf(" %u", id);
    printf("\n");

    // 2. Los IDs pedidos deben responder
    int faltan = 0;
    for (size_t i = 0; i < N_MOTORES; i++) {
        uint16_t modelo = 0;
        uint8_t volt = 0, temp = 0;
        if (read16(MOTORES[i], DXL_REG_MODEL, &modelo)) {
            printf("ID %u: SIN RESPUESTA\n", MOTORES[i]);
            faltan++;
            continue;
        }
        read8(MOTORES[i], DXL_REG_VOLTAGE, &volt);
        read8(MOTORES[i], DXL_REG_TEMPERATURE, &temp);
        printf("ID %u: modelo %u (AX-12A = 12) | %.1f V | %u C\n",
               MOTORES[i], modelo, volt / 10.0, temp);
    }
    if (faltan) { printf("Corregir conexiones o IDs antes de mover.\n"); return; }

#if RUN_POSICION
    for (size_t i = 0; i < N_MOTORES; i++) prueba_posicion(MOTORES[i]);
#endif
#if RUN_SIMULTANEO
    if (N_MOTORES > 1) prueba_simultanea();
#endif
#if RUN_WHEEL_TEST
    for (size_t i = 0; i < N_MOTORES; i++) prueba_continuo(MOTORES[i]);
#endif
#if RUN_SWEEP
    for (size_t i = 0; i < N_MOTORES; i++) barrido_velocidad(MOTORES[i]);
#endif

    printf("\nPrueba terminada. Copiar esta salida en tests/hardware-results/\n");
}
