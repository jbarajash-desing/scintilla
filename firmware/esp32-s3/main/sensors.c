#include "sensors.h"
#include "board_pins.h"
#include "replay.h"

// Lecturas por canal que se promedian en cada muestra. El ADC del ESP32-S3
// es ruidoso; como la salida del Muscle Sensor ya es una envolvente lenta,
// promediar 4 lecturas no pierde informacion y limpia el ruido del ADC.
#define EMG_OVERSAMPLE 4

#if !REPLAY_MODE
static adc_oneshot_unit_handle_t adc_handle;

static esp_err_t leer_canal(adc_channel_t ch, int *out)
{
    int acum = 0;
    for (int i = 0; i < EMG_OVERSAMPLE; i++) {
        int raw;
        esp_err_t err = adc_oneshot_read(adc_handle, ch, &raw);
        if (err != ESP_OK) {
            return err;
        }
        acum += raw;
    }
    *out = (acum + EMG_OVERSAMPLE / 2) / EMG_OVERSAMPLE;
    return ESP_OK;
}

esp_err_t sensors_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &adc_handle);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,       // ~0 a 3.1 V
        .bitwidth = ADC_BITWIDTH_12,
    };
    err = adc_oneshot_config_channel(adc_handle, EMG_BICEP_CH, &chan_cfg);
    if (err != ESP_OK) {
        return err;
    }
    return adc_oneshot_config_channel(adc_handle, EMG_TRICEP_CH, &chan_cfg);
}

esp_err_t sensors_read(sensor_frame_t *out)
{
    esp_err_t err = leer_canal(EMG_BICEP_CH, &out->emg_bicep);
    if (err != ESP_OK) {
        return err;
    }
    return leer_canal(EMG_TRICEP_CH, &out->emg_tricep);
}
#else // REPLAY_MODE: sin ADC, las muestras vienen del PC (replay.c)

esp_err_t sensors_init(void)
{
    return ESP_OK;
}

esp_err_t sensors_read(sensor_frame_t *out)
{
    return replay_pop(&out->emg_bicep, &out->emg_tricep);
}

#endif
