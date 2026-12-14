#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "dxl_proto.h"
#include "test_config.h"

typedef struct { uint32_t baud; uint8_t reg; } dxl_baud_t;
static const dxl_baud_t BAUDS[] = {
    {1000000, 1}, {500000, 3}, {400000, 4}, {250000, 7},
    {200000, 9}, {115200, 16}, {57600, 34}, {19200, 103}, {9600, 207}
};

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
    ESP_ERROR_CHECK(uart_set_pin(DXL_UART, PIN_DXL_TX, PIN_DXL_RX, PIN_DXL_DIR, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_set_mode(DXL_UART, UART_MODE_RS485_HALF_DUPLEX));
}

static int ping_once(uint8_t id)
{
    uint8_t tx[16], rx[16], rid, err;
    const uint8_t *rp;
    size_t rn, len = dxl_build_packet(tx, id, DXL_INST_PING, NULL, 0);

    uart_flush_input(DXL_UART);
    uart_write_bytes(DXL_UART, tx, len);
    uart_wait_tx_done(DXL_UART, pdMS_TO_TICKS(10));

    int got = uart_read_bytes(DXL_UART, rx, 6, pdMS_TO_TICKS(TIMEOUT_MS));
    if (got < 6 || dxl_parse_status(rx, got, &rid, &err, &rp, &rn) != 0) return -1;
    return (rid == id) ? 0 : -1;
}

void app_main(void)
{
    bus_init();
    printf("\n=== Escaner de Frecuencia AX-12A ===\n");
    vTaskDelay(pdMS_TO_TICKS(3000));

    for (size_t b = 0; b < sizeof(BAUDS)/sizeof(BAUDS[0]); b++) {
        uart_set_baudrate(DXL_UART, BAUDS[b].baud);
        vTaskDelay(pdMS_TO_TICKS(20));
        printf("Probando %7lu bps... ", (unsigned long)BAUDS[b].baud);
        fflush(stdout);

        int hallados = 0;
        for (int id = 1; id <= 253; id++) {
            if (ping_once((uint8_t)id) == 0) {
                if (!hallados) printf("\n");
                printf("  -> ID %d @ %lu bps\n", id, (unsigned long)BAUDS[b].baud);
                hallados++;
            }
        }
        if (!hallados) printf("sin respuesta\n");
    }
    printf("Escaneo terminado.\n");
}
