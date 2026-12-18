#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "mic_adc.h"
#include "sound_detector.h"

static const char *TAG = "main";

/* Tarea de audio: lee frames por DMA y los pasa al detector. */
static void audio_task(void *arg)
{
    (void)arg;
    static uint16_t frame[CONFIG_AUDIO_FRAME_SAMPLES];

    while (1) {
        size_t n = 0;
        esp_err_t err = mic_adc_read_frame(frame, CONFIG_AUDIO_FRAME_SAMPLES, &n, 100);
        if (err == ESP_OK) {
            sound_detector_process_frame(frame, n);
        } else if (err != ESP_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "mic_adc_read_frame: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

/* Punto de enganche para reconocimiento de comandos (ejemplo vacío).
 * Aquí llegarían frames completos + info (envolvente, DC, activo).
 * Descomentar y registrar con sound_detector_set_frame_hook() cuando toque.
 *
 * static void on_frame(const uint16_t *s, size_t n,
 *                      const sound_detector_info_t *info, void *ctx)
 * {
 *     // TODO: features (MFCC/energía por bandas), VAD, modelo, etc.
 * }
 */

void app_main(void)
{
    /* Salida digital */
    gpio_config_t out_cfg = {
        .pin_bit_mask = 1ULL << CONFIG_AUDIO_OUT_GPIO,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out_cfg));
    gpio_set_level(CONFIG_AUDIO_OUT_GPIO, 0);

#if CONFIG_AUDIO_DO_GPIO >= 0
    gpio_config_t do_cfg = {
        .pin_bit_mask = 1ULL << CONFIG_AUDIO_DO_GPIO,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&do_cfg));
#endif

    /* Detector */
    sound_detector_cfg_t dcfg = {
        .threshold         = CONFIG_AUDIO_THRESHOLD, /* 0 = automático */
        .release_threshold = 0,                      /* 0 = 60% del umbral */
        .dc_offset         = 2048,                   /* solo si auto_calibrate = false */
        .auto_calibrate    = true,
        .sample_rate_hz    = CONFIG_AUDIO_SAMPLE_RATE_HZ,
        .calib_ms          = CONFIG_AUDIO_CALIB_MS,
        .hold_ms           = CONFIG_AUDIO_HOLD_MS,
        .attack_shift      = 2,
        .release_shift     = 8,
        .dc_track_shift    = 15,
    };
    ESP_ERROR_CHECK(sound_detector_init(&dcfg));
    /* sound_detector_set_frame_hook(on_frame, NULL); */

    /* Micrófono (ADC continuo + DMA) */
    mic_adc_cfg_t mcfg = {
        .sample_rate_hz = CONFIG_AUDIO_SAMPLE_RATE_HZ,
        .frame_samples  = CONFIG_AUDIO_FRAME_SAMPLES,
    };
    ESP_ERROR_CHECK(mic_adc_init(&mcfg));
    ESP_ERROR_CHECK(mic_adc_start());

    ESP_LOGI(TAG, "Calibrando %d ms: mantén silencio...", CONFIG_AUDIO_CALIB_MS);
    xTaskCreate(audio_task, "audio", 4096, NULL, 5, NULL);

    uint8_t last = 0;
    uint32_t tick = 0;
    while (1) {
        uint8_t out = sound_detector_get_output();
        gpio_set_level(CONFIG_AUDIO_OUT_GPIO, out);

        if (out != last) {
            ESP_LOGI(TAG, "salida=%u", out);
            last = out;
        }

        if (++tick >= 100) { /* ~1 s */
            tick = 0;
            sound_detector_info_t i;
            sound_detector_get_info(&i);
            if (!i.calibrated) {
                ESP_LOGI(TAG, "calibrando...");
            } else {
#if CONFIG_AUDIO_DO_GPIO >= 0
                ESP_LOGI(TAG, "dc=%d noise=%d p2p=%d env=%d on/off=%d/%d out=%u DO=%d",
                         i.dc_offset, i.noise_rms, i.peak_to_peak, i.envelope,
                         i.on_threshold, i.off_threshold, i.active,
                         gpio_get_level(CONFIG_AUDIO_DO_GPIO));
#else
                ESP_LOGI(TAG, "dc=%d noise=%d p2p=%d env=%d on/off=%d/%d out=%u",
                         i.dc_offset, i.noise_rms, i.peak_to_peak, i.envelope,
                         i.on_threshold, i.off_threshold, i.active);
#endif
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
