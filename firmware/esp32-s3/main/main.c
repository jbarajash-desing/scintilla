#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sensors.h"

#define SAMPLE_PERIOD_MS 5                          // 200 Hz
#define SAMPLE_PERIOD_US (SAMPLE_PERIOD_MS * 1000)

static const char *TAG = "scintilla";
static TaskHandle_t s_sampler_task;

// Se ejecuta cada 5 ms en la tarea de esp_timer (no es ISR). Solo avisa.
static void sample_tick_cb(void *arg)
{
    (void)arg;
    xTaskNotifyGive(s_sampler_task);
}

void app_main(void)
{
    ESP_ERROR_CHECK(sensors_init());
    s_sampler_task = xTaskGetCurrentTaskHandle();

    // Reloj de muestreo por esp_timer: no depende de CONFIG_FREERTOS_HZ.
    const esp_timer_create_args_t timer_args = {
        .callback = sample_tick_cb,
        .name = "emg_tick",
        .dispatch_method = ESP_TIMER_TASK,
    };
    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer));

    printf("t_ms,emg1,emg2\n");
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, SAMPLE_PERIOD_US));

    sensor_frame_t frame = {0};
    int64_t tick = 0;

    while (1) {
        // pending > 1 significa que se acumularon ticks (nos atrasamos)
        uint32_t pending = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        tick += pending;
        if (pending > 1) {
            ESP_LOGW(TAG, "muestras perdidas: %lu", (unsigned long)(pending - 1));
        }

        // Timestamp sobre rejilla exacta de 5 ms: una muestra perdida se ve
        // como un salto de 10 ms en t_ms (el grabador la cuenta).
        frame.timestamp_ms = tick * SAMPLE_PERIOD_MS;

        if (sensors_read(&frame) == ESP_OK) {
            printf("%lld,%d,%d\n", (long long)frame.timestamp_ms,
                   frame.emg_bicep, frame.emg_tricep);
        }
    }
}
