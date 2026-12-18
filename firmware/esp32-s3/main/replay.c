// Entrada de EMG por serie para probar el firmware con grabaciones (ver replay.h).
//
// Protocolo (ASCII, una orden por linea, desde el PC):
//   S,<emg1>,<emg2>   una muestra cruda (ADC 12 bits). emg1 = biceps, emg2 = triceps
//   B                 pulsacion del boton (cambio de articulacion / avance de calibracion)
//   F                 vaciar la cola de muestras (el PC lo manda antes de cada fase de calibracion)
//   R                 pone a cero las estadisticas (el PC lo manda al empezar la prueba)
//   Q                 imprime estadisticas: "# REPLAY: ..."
#include "replay.h"

#if REPLAY_MODE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Como llegan los bytes del PC:
//   1 = driver USB-Serial-JTAG (el USB nativo del ESP32-S3), independiente de la consola configurada
//   0 = stdin de la consola (UART o USB segun menuconfig)
#ifndef REPLAY_RX_USB_JTAG
#define REPLAY_RX_USB_JTAG 1
#endif

#if REPLAY_RX_USB_JTAG
#include "driver/usb_serial_jtag.h"
#endif

#define FIFO_N      64          // ~320 ms de colchon; potencia de 2
#define RX_PRIO     5           // por encima de app_main (1): el FIFO del USB es de solo 64 bytes
#define RX_CORE     0

typedef struct { int16_t a, b; } muestra_t;

static muestra_t s_fifo[FIFO_N];
static uint32_t s_wr, s_rd;                 // indices crecientes; ocupacion = wr - rd
static volatile bool s_button;
static uint32_t s_rx, s_pop, s_underrun, s_overflow, s_bad;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void fifo_push(int a, int b)
{
    portENTER_CRITICAL(&s_mux);
    if (s_wr - s_rd >= FIFO_N) {            // el PC va mas rapido que la placa: descartar la mas antigua
        s_rd++;
        s_overflow++;
    }
    s_fifo[s_wr % FIFO_N] = (muestra_t){ (int16_t)a, (int16_t)b };
    s_wr++;
    s_rx++;
    portEXIT_CRITICAL(&s_mux);
}

esp_err_t replay_pop(int *emg_bicep, int *emg_tricep)
{
    esp_err_t r = ESP_ERR_NOT_FOUND;
    portENTER_CRITICAL(&s_mux);
    if (s_wr != s_rd) {
        muestra_t m = s_fifo[s_rd % FIFO_N];
        s_rd++;
        s_pop++;
        *emg_bicep = m.a;
        *emg_tricep = m.b;
        r = ESP_OK;
    } else {
        s_underrun++;                       // llego el tick y aun no habia dato
    }
    portEXIT_CRITICAL(&s_mux);
    return r;
}

bool replay_take_button(void)
{
    if (!s_button) return false;
    s_button = false;
    return true;
}

static void parse_line(char *l)
{
    if (l[0] == 'S' && l[1] == ',') {
        char *end1, *end2;
        long a = strtol(l + 2, &end1, 10);
        if (end1 == l + 2 || *end1 != ',') { s_bad++; return; }
        long b = strtol(end1 + 1, &end2, 10);
        if (end2 == end1 + 1 || a < 0 || a > 4095 || b < 0 || b > 4095) { s_bad++; return; }
        fifo_push((int)a, (int)b);
    } else if (l[0] == 'B' && l[1] == 0) {
        s_button = true;
    } else if (l[0] == 'F' && l[1] == 0) {
        portENTER_CRITICAL(&s_mux);
        s_rd = s_wr;
        portEXIT_CRITICAL(&s_mux);
    } else if (l[0] == 'R' && l[1] == 0) {
        portENTER_CRITICAL(&s_mux);
        s_rx = s_pop = s_underrun = s_overflow = s_bad = 0;
        portEXIT_CRITICAL(&s_mux);
    } else if (l[0] == 'Q' && l[1] == 0) {
        printf("# REPLAY: recibidas=%lu usadas=%lu ticks_sin_dato=%lu descartadas_por_cola_llena=%lu lineas_invalidas=%lu\n",
               (unsigned long)s_rx, (unsigned long)s_pop, (unsigned long)s_underrun,
               (unsigned long)s_overflow, (unsigned long)s_bad);
    } else if (l[0]) {
        s_bad++;
    }
}

static char s_line[40];
static size_t s_n;

static void feed(const char *buf, int r)
{
    for (int i = 0; i < r; i++) {
        char c = buf[i];
        if (c == '\n' || c == '\r') {
            s_line[s_n] = 0;
            if (s_n) parse_line(s_line);
            s_n = 0;
        } else if (s_n < sizeof(s_line) - 1) {
            s_line[s_n++] = c;
        } else {
            s_n = 0;                        // linea demasiado larga: descartar
            s_bad++;
        }
    }
}

static void rx_task(void *arg)
{
    (void)arg;
    char buf[64];

#if REPLAY_RX_USB_JTAG
    while (1) {
        // Bloquea hasta que haya datos (maximo 2 ticks); vuelve en cuanto llega algo
        int r = usb_serial_jtag_read_bytes(buf, sizeof(buf), pdMS_TO_TICKS(20));
        if (r > 0) feed(buf, r);
    }
#else
    // stdin sin bloqueo: read() devuelve -1/EAGAIN si no hay datos
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL, 0) | O_NONBLOCK);
    while (1) {
        ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
        if (r <= 0) {
            vTaskDelay(1);                  // 1 tick (<= 10 ms): como mucho 2 muestras (24 bytes) en espera
            continue;
        }
        feed(buf, (int)r);
    }
#endif
}

void replay_init(void)
{
    printf("# MODO REPLAY: el EMG llega por serie desde el PC (sin ADC). Ejecuta replay_pc.py\n");
#if REPLAY_RX_USB_JTAG
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = 1024;
    esp_err_t e = usb_serial_jtag_driver_install(&cfg);
    if (e != ESP_OK) {
        printf("# FALLO REPLAY: no se pudo instalar el driver USB-Serial-JTAG (%d)\n", e);
    }
#endif
    xTaskCreatePinnedToCore(rx_task, "replay_rx", 4096, NULL, RX_PRIO, NULL, RX_CORE);
}

#endif // REPLAY_MODE
