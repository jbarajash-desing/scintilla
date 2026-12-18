#include <stdlib.h>
#include "esp_log.h"
#include "esp_idf_version.h"
#include "soc/soc_caps.h"
#include "mic_adc.h"

/* ADC_ATTEN_DB_12 aparece en IDF 5.2; antes se llamaba DB_11 (mismo valor). */
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 2, 0)
#define MIC_ATTEN ADC_ATTEN_DB_11
#else
#define MIC_ATTEN ADC_ATTEN_DB_12   /* rango ~0..3.1 V: tolera el DC alto de módulos 3.3 V */
#endif

static const char *TAG = "mic_adc";

static adc_continuous_handle_t s_handle = NULL;
static uint8_t *s_raw = NULL;
static size_t   s_frame_samples = 0;
static bool     s_running = false;

esp_err_t mic_adc_init(const mic_adc_cfg_t *cfg_in)
{
    if (s_handle) return ESP_ERR_INVALID_STATE;

    mic_adc_cfg_t cfg = cfg_in ? *cfg_in : (mic_adc_cfg_t)MIC_ADC_DEFAULT_CFG();
    if (cfg.frame_samples == 0 ||
        cfg.sample_rate_hz < SOC_ADC_SAMPLE_FREQ_THRES_LOW ||
        cfg.sample_rate_hz > SOC_ADC_SAMPLE_FREQ_THRES_HIGH) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t frame_bytes = cfg.frame_samples * SOC_ADC_DIGI_RESULT_BYTES;
    s_raw = malloc(frame_bytes);
    if (!s_raw) return ESP_ERR_NO_MEM;

    adc_continuous_handle_cfg_t hcfg = {
        .max_store_buf_size = frame_bytes * 4,  /* 4 frames de colchón */
        .conv_frame_size    = frame_bytes,
    };
    esp_err_t err = adc_continuous_new_handle(&hcfg, &s_handle);
    if (err != ESP_OK) goto fail;

    adc_digi_pattern_config_t pattern = {
        .atten     = MIC_ATTEN,
        .channel   = MIC_ADC_CHANNEL,
        .unit      = MIC_ADC_UNIT,
        .bit_width = ADC_BITWIDTH_12,
    };
    adc_continuous_config_t dig = {
        .pattern_num    = 1,
        .adc_pattern    = &pattern,
        .sample_freq_hz = cfg.sample_rate_hz,
        .conv_mode      = ADC_CONV_SINGLE_UNIT_1,
        .format         = ADC_DIGI_OUTPUT_FORMAT_TYPE2,
    };
    err = adc_continuous_config(s_handle, &dig);
    if (err != ESP_OK) goto fail;

    s_frame_samples = cfg.frame_samples;
    ESP_LOGI(TAG, "ADC continuo: %u Hz, frame=%u muestras, GPIO0",
             (unsigned)cfg.sample_rate_hz, (unsigned)cfg.frame_samples);
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "init fallo: %s", esp_err_to_name(err));
    if (s_handle) { adc_continuous_deinit(s_handle); s_handle = NULL; }
    free(s_raw); s_raw = NULL;
    return err;
}

esp_err_t mic_adc_start(void)
{
    if (!s_handle) return ESP_ERR_INVALID_STATE;
    if (s_running) return ESP_OK;
    esp_err_t err = adc_continuous_start(s_handle);
    if (err == ESP_OK) s_running = true;
    return err;
}

esp_err_t mic_adc_stop(void)
{
    if (!s_handle || !s_running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = adc_continuous_stop(s_handle);
    if (err == ESP_OK) s_running = false;
    return err;
}

esp_err_t mic_adc_deinit(void)
{
    if (!s_handle) return ESP_ERR_INVALID_STATE;
    if (s_running) mic_adc_stop();
    esp_err_t err = adc_continuous_deinit(s_handle);
    s_handle = NULL;
    free(s_raw); s_raw = NULL;
    return err;
}

esp_err_t mic_adc_read_frame(uint16_t *out, size_t max_samples,
                             size_t *out_samples, uint32_t timeout_ms)
{
    if (!s_handle || !s_running || !out || !out_samples) return ESP_ERR_INVALID_STATE;
    *out_samples = 0;

    size_t want = max_samples < s_frame_samples ? max_samples : s_frame_samples;
    uint32_t got = 0;
    esp_err_t err = adc_continuous_read(s_handle, s_raw,
                                        want * SOC_ADC_DIGI_RESULT_BYTES,
                                        &got, timeout_ms);
    if (err != ESP_OK && !(err == ESP_ERR_TIMEOUT && got > 0)) return err;

    size_t n = 0;
    for (uint32_t i = 0; i + SOC_ADC_DIGI_RESULT_BYTES <= got && n < want;
         i += SOC_ADC_DIGI_RESULT_BYTES) {
        adc_digi_output_data_t *p = (adc_digi_output_data_t *)&s_raw[i];
        if (p->type2.channel == MIC_ADC_CHANNEL) {
            out[n++] = (uint16_t)p->type2.data;
        }
    }
    *out_samples = n;
    return n ? ESP_OK : ESP_ERR_TIMEOUT;
}
