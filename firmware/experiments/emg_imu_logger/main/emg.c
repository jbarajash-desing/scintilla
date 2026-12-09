// 2 x MPU6050 (I2C) + 2 x EMG (ADC) - ESP-IDF v5.2 o superior, ESP32-C3 / ESP32-S3
#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_timer.h"

#include "config.h"

static i2c_master_dev_handle_t imu[2];
static adc_oneshot_unit_handle_t adc;

static esp_err_t mpu_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(dev, buf, sizeof(buf), 100);
}

// out: ax, ay, az [g], gx, gy, gz [grados/s]. NAN si falla la lectura.
static void mpu_read(i2c_master_dev_handle_t dev, float out[6])
{
    uint8_t reg = 0x3B, d[14];
    if (i2c_master_transmit_receive(dev, &reg, 1, d, sizeof(d), 100) != ESP_OK) {
        for (int i = 0; i < 6; i++) out[i] = NAN;
        return;
    }
    for (int i = 0; i < 3; i++) {
        out[i]     = (int16_t)((d[2 * i] << 8) | d[2 * i + 1]) / 16384.0f;      // +-2 g
        out[i + 3] = (int16_t)((d[8 + 2 * i] << 8) | d[9 + 2 * i]) / 131.0f;    // +-250 dps
    }
}

static void i2c_setup(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    for (int i = 0; i < 2; i++) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = 0x68 + i,
            .scl_speed_hz = 400000,
        };
        ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &imu[i]));
        ESP_ERROR_CHECK(mpu_write(imu[i], 0x6B, 0x00));  // despertar
        ESP_ERROR_CHECK(mpu_write(imu[i], 0x1A, 0x03));  // filtro pasa bajas ~44 Hz
        ESP_ERROR_CHECK(mpu_write(imu[i], 0x1B, 0x00));  // giro +-250 dps
        ESP_ERROR_CHECK(mpu_write(imu[i], 0x1C, 0x00));  // acel +-2 g
    }
}

static void adc_setup(void)
{
    adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));

    adc_oneshot_chan_cfg_t cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, EMG1_CH, &cfg));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, EMG2_CH, &cfg));
}

void app_main(void)
{
    i2c_setup();
    adc_setup();

    printf("t_ms,emg1,emg2,ax1,ay1,az1,gx1,gy1,gz1,ax2,ay2,az2,gx2,gy2,gz2\n");
    TickType_t last = xTaskGetTickCount();

    while (1) {
        int e1 = 0, e2 = 0;
        ESP_ERROR_CHECK(adc_oneshot_read(adc, EMG1_CH, &e1));
        ESP_ERROR_CHECK(adc_oneshot_read(adc, EMG2_CH, &e2));

        printf("%lld,%d,%d", esp_timer_get_time() / 1000, e1, e2);
        for (int i = 0; i < 2; i++) {
            float v[6];
            mpu_read(imu[i], v);
            for (int j = 0; j < 6; j++) printf(",%.2f", v[j]);
        }
        printf("\n");

        vTaskDelayUntil(&last, pdMS_TO_TICKS(5));  // 200 Hz (requiere tick de 1000 Hz)
    }
}
