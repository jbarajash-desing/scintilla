#include "sensors.h"
#include "board_pins.h"
#include <math.h>
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"

#define RAD_TO_DEG 57.2957795f

// Estructura de Filtro de Kalman 1D (estima angulo y sesgo del giroscopio)
typedef struct {
    float angle;      // Estado 1: Angulo estimado [deg]
    float bias;       // Estado 2: Sesgo del giroscopio [deg/s]
    float P[2][2];    // Matriz de covarianza del error
    float Q_angle;    // Ruido de proceso del angulo
    float Q_bias;     // Ruido de proceso del sesgo
    float R_measure;  // Ruido de medicion del acelerometro
} kalman_1d_t;

static i2c_master_dev_handle_t dev_imu[2];
static adc_oneshot_unit_handle_t adc_handle;

// 2 IMUs x 2 ejes (0 = pitch, 1 = roll)
static kalman_1d_t kf[2][2];
static bool filter_initialized[2] = {false, false};

static void kalman_init(kalman_1d_t *k, float initial_angle) {
    k->angle = initial_angle;
    k->bias = 0.0f;
    k->P[0][0] = 0.0f;
    k->P[0][1] = 0.0f;
    k->P[1][0] = 0.0f;
    k->P[1][1] = 0.0f;
    // Parametros estandar ajustados para MPU6050
    k->Q_angle = 0.001f;
    k->Q_bias = 0.003f;
    k->R_measure = 0.03f;
}

static float kalman_update(kalman_1d_t *k, float new_angle, float new_rate, float dt) {
    // 1. Prediccion del estado
    float rate = new_rate - k->bias;
    k->angle += dt * rate;

    // Actualizacion de covarianza a priori
    k->P[0][0] += dt * (dt * k->P[1][1] - k->P[0][1] - k->P[1][0] + k->Q_angle);
    k->P[0][1] -= dt * k->P[1][1];
    k->P[1][0] -= dt * k->P[1][1];
    k->P[1][1] += k->Q_bias * dt;

    // 2. Correccion con medicion del acelerometro
    float y = new_angle - k->angle;                 // Innovacion
    float S = k->P[0][0] + k->R_measure;            // Covarianza de innovacion
    float K0 = k->P[0][0] / S;                      // Ganancia de Kalman
    float K1 = k->P[1][0] / S;

    k->angle += K0 * y;
    k->bias  += K1 * y;

    // Actualizacion de covarianza a posteriori
    float P00_temp = k->P[0][0];
    float P01_temp = k->P[0][1];

    k->P[0][0] -= K0 * P00_temp;
    k->P[0][1] -= K0 * P01_temp;
    k->P[1][0] -= K1 * P00_temp;
    k->P[1][1] -= K1 * P01_temp;

    return k->angle;
}

static esp_err_t mpu_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val) {
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(dev, buf, sizeof(buf), 50);
}

static void mpu_read_raw(i2c_master_dev_handle_t dev, imu_data_t *imu) {
    uint8_t reg = 0x3B;
    uint8_t d[14];
    if (i2c_master_transmit_receive(dev, &reg, 1, d, sizeof(d), 50) != ESP_OK) {
        imu->ax = imu->ay = imu->az = NAN;
        imu->gx = imu->gy = imu->gz = NAN;
        imu->valid = false;
        return;
    }
    imu->ax = (int16_t)((d[0] << 8) | d[1]) / 16384.0f;
    imu->ay = (int16_t)((d[2] << 8) | d[3]) / 16384.0f;
    imu->az = (int16_t)((d[4] << 8) | d[5]) / 16384.0f;
    imu->gx = (int16_t)((d[8] << 8) | d[9]) / 131.0f;
    imu->gy = (int16_t)((d[10] << 8) | d[11]) / 131.0f;
    imu->gz = (int16_t)((d[12] << 8) | d[13]) / 131.0f;
    imu->valid = true;
}

static void update_orientation(int idx, imu_data_t *imu, float dt) {
    if (!imu->valid) {
        imu->pitch = NAN;
        imu->roll = NAN;
        filter_initialized[idx] = false; // Reiniciar Kalman al recuperar la IMU
        return;
    }

    float acc_pitch = atan2f(-imu->ax, sqrtf(imu->ay * imu->ay + imu->az * imu->az)) * RAD_TO_DEG;
    float acc_roll  = atan2f(imu->ay, imu->az) * RAD_TO_DEG;

    if (!filter_initialized[idx] || dt <= 0.0f || dt > 0.5f) {
        kalman_init(&kf[idx][0], acc_pitch);
        kalman_init(&kf[idx][1], acc_roll);
        imu->pitch = acc_pitch;
        imu->roll  = acc_roll;
        filter_initialized[idx] = true;
    } else {
        imu->pitch = kalman_update(&kf[idx][0], acc_pitch, imu->gy, dt);
        imu->roll  = kalman_update(&kf[idx][1], acc_roll,  imu->gx, dt);
    }
}

esp_err_t sensors_init(void) {
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    uint8_t addrs[2] = {IMU_ADDR_BACK, IMU_ADDR_BICEP};
    for (int i = 0; i < 2; i++) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addrs[i],
            .scl_speed_hz = I2C_FREQ_HZ,
        };
        ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &dev_imu[i]));
        if (mpu_write(dev_imu[i], 0x6B, 0x00) == ESP_OK) {
            mpu_write(dev_imu[i], 0x1A, 0x03); // DLPF ~44 Hz
            mpu_write(dev_imu[i], 0x1B, 0x00); // +-250 deg/s
            mpu_write(dev_imu[i], 0x1C, 0x00); // +-2 g
        }
    }

    adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, EMG_BICEP_CH, &chan_cfg));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, EMG_TRICEP_CH, &chan_cfg));

    return ESP_OK;
}

void sensors_read(sensor_frame_t *out, float dt_sec) {
    adc_oneshot_read(adc_handle, EMG_BICEP_CH, &out->emg_bicep);
    adc_oneshot_read(adc_handle, EMG_TRICEP_CH, &out->emg_tricep);

    mpu_read_raw(dev_imu[0], &out->imu_back);
    mpu_read_raw(dev_imu[1], &out->imu_bicep);

    update_orientation(0, &out->imu_back, dt_sec);
    update_orientation(1, &out->imu_bicep, dt_sec);

    if (out->imu_back.valid && out->imu_bicep.valid) {
        out->rel_pitch = out->imu_bicep.pitch - out->imu_back.pitch;
        out->rel_roll  = out->imu_bicep.roll  - out->imu_back.roll;
    } else {
        out->rel_pitch = NAN;
        out->rel_roll  = NAN;
    }
}
