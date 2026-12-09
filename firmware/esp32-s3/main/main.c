#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "sensors.h"

#define SAMPLE_PERIOD_MS 5  // 200 Hz

void app_main(void) {
    ESP_ERROR_CHECK(sensors_init());

    printf("t_ms,emg1,emg2,ax1,ay1,az1,gx1,gy1,gz1,ax2,ay2,az2,gx2,gy2,gz2,rel_pitch,rel_roll\n");

    sensor_frame_t frame = {0};
    TickType_t last_wake = xTaskGetTickCount();
    int64_t previo = esp_timer_get_time();

    while (1) {
        int64_t ahora = esp_timer_get_time();
        float dt = (ahora - previo) / 1e6f;
        previo = ahora;

        frame.timestamp_ms = ahora / 1000;
        sensors_read(&frame, dt);

        printf("%lld,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
               frame.timestamp_ms,
               frame.emg_bicep, frame.emg_tricep,
               frame.imu_back.ax, frame.imu_back.ay, frame.imu_back.az,
               frame.imu_back.gx, frame.imu_back.gy, frame.imu_back.gz,
               frame.imu_bicep.ax, frame.imu_bicep.ay, frame.imu_bicep.az,
               frame.imu_bicep.gx, frame.imu_bicep.gy, frame.imu_bicep.gz,
               frame.rel_pitch, frame.rel_roll);

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}
