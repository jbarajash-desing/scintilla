// Melodia Polifonica a 3 Voces en Dynamixel AX-12A (Super Mario Bros).
// Motor 1: Melodia principal | Motor 2: Armonia/Contrapunto | Motor 3: Bajo ritmico.
// Requiere dxl_proto.h, dxl_proto.c y test_config.h.

#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_rom_sys.h"
#include "dxl_proto.h"
#include "test_config.h"

#define N_MOTORES (sizeof(MOTORES) / sizeof(MOTORES[0]))

// --- AJUSTE FINO DE AFINACION Y TEMPO ---
// Si notas la cancion muy grave o muy aguda segun el voltaje de tu fuente,
// ajusta FACTOR_AFINACION (ej. 1.05 sube un poco el tono, 0.95 lo baja).
#define FACTOR_AFINACION  1.00f
// Multiplica la velocidad de la cancion (1.0 = tempo original, 0.85 = mas rapido)
#define FACTOR_TEMPO      1.00f

// --- TABLA DE NOTAS BASE (Velocidad AX-12A: 0 a 1023) ---
#define OFF     0
// Octava 3 (Bajo)
#define MI3     151
#define FA3     160
#define SOL3    180
#define LA3     202
#define SI3     227
// Octava 4 (Armonia / Medio)
#define DO4     240
#define DO4_S   255
#define RE4     270
#define RE4_S   286
#define MI4     303
#define FA4     321
#define FA4_S   340
#define SOL4    360
#define SOL4_S  382
#define LA4     405
#define SI4_B   429
#define SI4     454
// Octava 5 (Melodia principal)
#define DO5     481
#define DO5_S   510
#define RE5     540
#define MI5     606
#define FA5     642
#define SOL5    720
#define LA5     810

typedef struct {
    uint16_t m1;          // Voz 1: Melodia principal (MOTORES[0])
    uint16_t m2;          // Voz 2: Armonia / Terceras (MOTORES[1])
    uint16_t m3;          // Voz 3: Bajo ritmico (MOTORES[2])
    uint16_t duracion_ms; // Duracion activa de la nota
    uint16_t pausa_ms;    // Silencio articulado entre notas
} paso_polifonico_t;

// Arreglo a 3 voces: Intro de Super Mario Bros
static const paso_polifonico_t PARTITURA[] = {
    // Compas 1: Mi5-Mi5-Mi5-Do5-Mi5-Sol5-Sol4
    { MI5,  DO5,  MI4,  125, 35 },
    { MI5,  DO5,  OFF,  125, 130 },
    { MI5,  DO5,  MI4,  125, 130 },
    { DO5,  SOL4, OFF,  125, 35 },
    { MI5,  DO5,  MI4,  125, 130 },
    { SOL5, MI5,  SOL4, 210, 210 },
    { SOL4, RE4,  SOL3, 210, 210 },

    // Compas 2: Do5 - Sol4 - Mi4 - La4 - Si4 - Sib4 - La4
    { DO5,  MI4,  DO4,  170, 130 },
    { SOL4, MI4,  SOL3, 170, 130 },
    { MI4,  DO4,  MI3,  170, 130 }, // Nota: si MI3 es muy lento, usa MI4
    { LA4,  FA4,  FA3,  145, 70 },
    { SI4,  SOL4, SOL3, 145, 70 },
    { SI4_B,FA4_S,FA4_S,125, 35 },
    { LA4,  FA4,  FA4,  145, 75 },

    // Compas 3: Tresillo (Sol4 - Mi5 - Sol5) - La5 - Fa5 - Sol5 - Mi5 - Do5 - Re5 - Si4
    { SOL4, MI4,  DO4,  115, 25 },
    { MI5,  DO5,  SOL4, 115, 25 },
    { SOL5, MI5,  DO5,  115, 35 },
    { LA5,  FA5,  FA4,  170, 80 },
    { FA5,  RE5,  RE4,  125, 35 },
    { SOL5, MI5,  MI4,  125, 110 },
    { MI5,  DO5,  DO4,  145, 75 },
    { DO5,  LA4,  LA3,  125, 35 },
    { RE5,  SI4,  SOL3, 125, 35 },
    { SI4,  SOL4, SOL3, 180, 140 },

    // Repeticion con cierre armonizado
    { DO5,  MI4,  DO4,  170, 130 },
    { SOL4, MI4,  SOL3, 170, 130 },
    { MI4,  DO4,  DO4,  170, 130 },
    { LA4,  FA4,  FA3,  145, 70 },
    { SI4,  SOL4, SOL3, 145, 70 },
    { SI4_B,FA4_S,FA4_S,125, 35 },
    { LA4,  FA4,  FA4,  145, 75 },

    { SOL4, MI4,  DO4,  115, 25 },
    { MI5,  DO5,  SOL4, 115, 25 },
    { SOL5, MI5,  DO5,  115, 35 },
    { LA5,  FA5,  FA4,  170, 80 },
    { FA5,  RE5,  RE4,  125, 35 },
    { SOL5, MI5,  MI4,  125, 110 },
    { MI5,  DO5,  DO4,  145, 75 },
    { DO5,  LA4,  LA3,  125, 35 },
    { RE5,  SI4,  SOL3, 125, 35 },
    { DO5,  SOL4, DO4,  380, 100 } // Acorde final Do Mayor (Do - Sol - Do)
};

// Reemplazo seguro para MI3 en caso de que sea muy lento en engranajes
#ifndef MI3
#define MI3 240
#endif

#define N_PASOS (sizeof(PARTITURA) / sizeof(PARTITURA[0]))

static uint16_t escalar_nota(uint16_t base)
{
    if (base == OFF) return 0;
    uint32_t val = (uint32_t)(base * FACTOR_AFINACION);
    if (val > 1023) val = 1023;
    if (val < 120) val = 120; // Evita zonas muertas donde el engranaje casi no suena
    return (uint16_t)val;
}

static void esperar_ms_preciso(uint16_t ms)
{
    uint32_t total_us = (uint32_t)(ms * FACTOR_TEMPO) * 1000UL;
    // Cede CPU a FreeRTOS en bloques de 10 ms para no disparar el Watchdog,
    // y ajusta el remanente exacto en microsegundos.
    while (total_us >= 10000) {
        vTaskDelay(pdMS_TO_TICKS(10));
        total_us -= 10000;
    }
    if (total_us > 0) {
        esp_rom_delay_us(total_us);
    }
}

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
    ESP_ERROR_CHECK(uart_set_mode(DXL_UART, UART_MODE_RS485_HALF_DUPLEX));
}

static void write16(uint8_t id, uint8_t reg, uint16_t v)
{
    uint8_t p[3] = { reg, (uint8_t)(v & 0xFF), (uint8_t)(v >> 8) };
    uint8_t tx[16];
    size_t len = dxl_build_packet(tx, id, DXL_INST_WRITE, p, 3);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));
}

static void write8(uint8_t id, uint8_t reg, uint8_t v)
{
    uint8_t p[2] = { reg, v };
    uint8_t tx[16];
    size_t len = dxl_build_packet(tx, id, DXL_INST_WRITE, p, 2);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));
}

static void sync_write_velocidades(const uint16_t *vels, size_t n)
{
    if (n > 8) n = 8;
    uint8_t p[2 + 8 * 3], tx[2 + 8 * 3 + 6];
    size_t k = 0;
    p[k++] = DXL_REG_MOVING_SPEED;
    p[k++] = 2;
    for (size_t i = 0; i < n; i++) {
        p[k++] = MOTORES[i];
        p[k++] = (uint8_t)(vels[i] & 0xFF);
        p[k++] = (uint8_t)(vels[i] >> 8);
    }
    size_t len = dxl_build_packet(tx, 0xFE, DXL_INST_SYNC_WRITE, p, k);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));
}

static void preparar_motores_wheel(void)
{
    for (size_t i = 0; i < N_MOTORES; i++) {
        uint8_t id = MOTORES[i];
        write16(id, DXL_REG_CW_LIMIT, 0);
        vTaskDelay(pdMS_TO_TICKS(15));
        write16(id, DXL_REG_CCW_LIMIT, 0);
        vTaskDelay(pdMS_TO_TICKS(15));
        write16(id, DXL_REG_TORQUE_LIMIT, 1023);
        vTaskDelay(pdMS_TO_TICKS(5));
        write16(id, DXL_REG_MOVING_SPEED, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
        write8(id, DXL_REG_TORQUE_EN, 1);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void restaurar_motores_posicion(void)
{
    uint16_t cero[8] = {0};
    sync_write_velocidades(cero, N_MOTORES);
    vTaskDelay(pdMS_TO_TICKS(20));

    for (size_t i = 0; i < N_MOTORES; i++) {
        uint8_t id = MOTORES[i];
        write8(id, DXL_REG_TORQUE_EN, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
        write16(id, DXL_REG_CW_LIMIT, 0);
        vTaskDelay(pdMS_TO_TICKS(15));
        write16(id, DXL_REG_CCW_LIMIT, 1023);
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

void app_main(void)
{
    bus_init();
    printf("\n=== Banda Polifonica Dynamixel AX-12A (%u motores) ===\n", (unsigned)N_MOTORES);
    printf("Voz 1: ID %u | Voz 2: ID %u | Bajo: ID %u\n",
           MOTORES[0], (N_MOTORES > 1 ? MOTORES[1] : 0), (N_MOTORES > 2 ? MOTORES[2] : 0));
    vTaskDelay(pdMS_TO_TICKS(3000));

    preparar_motores_wheel();

    uint16_t vels[8] = {0};
    uint16_t freno[8] = {0};
    uint16_t silencio[8] = {0};
    uint16_t dir = 0;

    for (size_t i = 0; i < N_PASOS; i++) {
        uint16_t notas_paso[3] = {
            escalar_nota(PARTITURA[i].m1),
            escalar_nota(PARTITURA[i].m2),
            escalar_nota(PARTITURA[i].m3)
        };

        for (size_t m = 0; m < N_MOTORES; m++) {
            uint16_t n = notas_paso[m % 3];
            // Cada motor gira en sentido opuesto a su vecino para equilibrar vibracion y mejorar el timbre
            uint16_t dir_motor = (m % 2 == 0) ? dir : (dir ^ 0x400);
            vels[m] = (n == 0) ? 0 : (n | dir_motor);
            // Pulso corto de contramarcha para frenar la inercia del engranaje al terminar la nota
            freno[m] = (n == 0) ? 0 : (150 | (dir_motor ^ 0x400));
        }

        // 1. Tocar acorde / notas simultaneas
        sync_write_velocidades(vels, N_MOTORES);
        esperar_ms_preciso(PARTITURA[i].duracion_ms);

        // 2. Corte seco (staccato) y pausa articulada
        if (PARTITURA[i].pausa_ms > 0) {
            if (PARTITURA[i].pausa_ms > 12) {
                sync_write_velocidades(freno, N_MOTORES);
                esp_rom_delay_us(6000); // 6 ms de freno activo
                sync_write_velocidades(silencio, N_MOTORES);
                esperar_ms_preciso(PARTITURA[i].pausa_ms - 6);
            } else {
                sync_write_velocidades(silencio, N_MOTORES);
                esperar_ms_preciso(PARTITURA[i].pausa_ms);
            }
        }

        dir ^= 0x400;
    }

    restaurar_motores_posicion();
    printf("Interpretacion finalizada.\n");
}
