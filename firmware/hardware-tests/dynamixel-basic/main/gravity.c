// Intro de Gravity Falls coordinada en 3 Dynamixel AX-12A.
// Requiere dxl_proto.h, dxl_proto.c y test_config.h.
// Asegurate de tener en test_config.h:
//   #define DXL_BAUD 115200
//   static const uint8_t MOTORES[] = {1, 2, 3}; // (tus 3 IDs sanos)

#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "dxl_proto.h"
#include "test_config.h"

#define N_MOTORES (sizeof(MOTORES) / sizeof(MOTORES[0]))

// --- TABLA DE AFINACION (Velocidad AX-12A: 0 a 1023) ---
#define SILENCIO  0
#define LA3       202
#define SI3_B     214   // Sib3
#define DO4       240
#define RE4       270
#define MI4       303
#define FA4       321
#define SOL4      360
#define LA4       405
#define SI4_B     429   // Sib4
#define DO5       481
#define DO5_S     510   // Do#5
#define RE5       540
#define MI5       606
#define FA5       642
#define SOL5      720
#define LA5       810

typedef struct {
    uint16_t voz1;        // Motor 1 y 2 (Melodia principal)
    uint16_t voz_bajo;    // Motor 3 (Acompanamiento / Bajo)
    uint16_t duracion_ms;
    uint16_t pausa_ms;
} compas_t;

// Tema principal de Gravity Falls (Re menor)
static const compas_t GRAVITY_FALLS[] = {
    // Arpegio inicial caracteristico (Re - Mi - Fa - La - Sol - La - Do)
    { RE4,  LA3,  160, 25 },
    { MI4,  LA3,  160, 25 },
    { FA4,  RE4,  320, 40 },
    { LA4,  RE4,  240, 30 },
    { SOL4, RE4,  240, 30 },
    { LA4,  RE4,  180, 25 },
    { DO4,  LA3,  380, 60 },

    // Segunda frase (Re - Mi - Fa - Mi - Sol - La - Sol - Fa)
    { RE4,  LA3,  160, 25 },
    { MI4,  LA3,  160, 25 },
    { FA4,  RE4,  280, 35 },
    { MI4,  RE4,  180, 25 },
    { SOL4, DO4,  260, 35 },
    { LA4,  DO4,  240, 30 },
    { SOL4, DO4,  240, 30 },
    { FA4,  RE4,  380, 70 },

    // Subida epica (Fa - Fa - Fa - La - La - Sol - Fa)
    { FA5,  RE4,  150, 35 },
    { FA5,  RE4,  150, 35 },
    { FA5,  RE4,  150, 35 },
    { LA5,  FA4,  160, 30 },
    { LA5,  FA4,  160, 30 },
    { SOL5, MI4,  160, 30 },
    { FA5,  RE4,  340, 50 },

    // Respuesta aguda (La - La - La - Sol - La - Sol - Fa)
    { LA5,  DO4,  150, 35 },
    { LA5,  DO4,  150, 35 },
    { LA5,  DO4,  150, 35 },
    { SOL5, DO4,  160, 30 },
    { LA5,  DO4,  160, 30 },
    { SOL5, DO4,  160, 30 },
    { FA5,  RE4,  360, 60 },

    // Cierre clasico (Fa - Fa - Fa - La - La - Sol - Fa - La - La - La - Do# - Re!)
    { FA5,  SI3_B, 140, 30 },
    { FA5,  SI3_B, 140, 30 },
    { FA5,  SI3_B, 140, 30 },
    { LA5,  SI3_B, 150, 30 },
    { LA5,  SI3_B, 150, 30 },
    { SOL5, SI3_B, 150, 30 },
    { FA5,  SI3_B, 300, 45 },

    { LA5,  LA3,  140, 30 },
    { LA5,  LA3,  140, 30 },
    { LA5,  LA3,  140, 30 },
    { DO5_S,LA3,  220, 30 }, // Tension antes del remate
    { RE5,  RE4,  550, 100 } // Nota final en octava
};

#define N_PASOS (sizeof(GRAVITY_FALLS) / sizeof(GRAVITY_FALLS[0]))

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
        vTaskDelay(pdMS_TO_TICKS(15)); // Margen seguro para escritura EEPROM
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
        vTaskDelay(pdMS_TO_TICKS(15)); // Margen seguro para escritura EEPROM
        write16(id, DXL_REG_CCW_LIMIT, 1023);
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

void app_main(void)
{
    bus_init();
    printf("\n=== Intro de Gravity Falls en %u Dynamixel AX-12A ===\n", (unsigned)N_MOTORES);
    printf("Iniciando en 3 segundos...\n");
    vTaskDelay(pdMS_TO_TICKS(3000));

    preparar_motores_wheel();

    uint16_t vels_actuales[8] = {0};
    uint16_t vels_silencio[8] = {0};
    uint16_t dir = 0;

    for (size_t i = 0; i < N_PASOS; i++) {
        for (size_t m = 0; m < N_MOTORES; m++) {
            // Si hay 3 motores, el tercero (indice 2) hace el bajo armonico
            uint16_t nota = (m == 2 && N_MOTORES >= 3) ? GRAVITY_FALLS[i].voz_bajo
                                                      : GRAVITY_FALLS[i].voz1;
            vels_actuales[m] = (nota == SILENCIO) ? 0 : (nota | dir);
        }

        sync_write_velocidades(vels_actuales, N_MOTORES);
        vTaskDelay(pdMS_TO_TICKS(GRAVITY_FALLS[i].duracion_ms));

        if (GRAVITY_FALLS[i].pausa_ms > 0) {
            sync_write_velocidades(vels_silencio, N_MOTORES);
            vTaskDelay(pdMS_TO_TICKS(GRAVITY_FALLS[i].pausa_ms));
        }

        dir ^= 0x400;
    }

    restaurar_motores_posicion();
    printf("Melodia terminada.\n");
}
