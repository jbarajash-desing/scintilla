#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_adc/adc_continuous.h"

/* ESP32-C3: ADC1 canal 0 = GPIO0 (ADC1 = GPIO0..GPIO4).
 * No se redefine ADC_CHANNEL_0 (ya existe en ESP-IDF): se usa un alias propio. */
#define MIC_ADC_UNIT    ADC_UNIT_1
#define MIC_ADC_CHANNEL ADC_CHANNEL_0

typedef struct {
    uint32_t sample_rate_hz;  /* 611 .. 83333 en ESP32-C3 */
    size_t   frame_samples;   /* muestras por frame (p. ej. 256) */
} mic_adc_cfg_t;

#define MIC_ADC_DEFAULT_CFG() { .sample_rate_hz = 16000, .frame_samples = 256 }

/* Crea el driver de ADC continuo (DMA). cfg == NULL usa los valores por defecto. */
esp_err_t mic_adc_init(const mic_adc_cfg_t *cfg);
esp_err_t mic_adc_start(void);
esp_err_t mic_adc_stop(void);
esp_err_t mic_adc_deinit(void);

/* Lee hasta max_samples (<= frame_samples) muestras de 12 bits (0..4095).
 * Bloquea hasta timeout_ms. Devuelve ESP_ERR_TIMEOUT si no llegaron datos. */
esp_err_t mic_adc_read_frame(uint16_t *out, size_t max_samples,
                             size_t *out_samples, uint32_t timeout_ms);
