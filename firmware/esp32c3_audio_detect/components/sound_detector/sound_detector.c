#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sound_detector.h"

#define MIN_AUTO_THRESHOLD 30   /* cuentas ADC */
#define SETTLE_MS          50   /* descartar arranque del ADC */

typedef struct {
    sound_detector_cfg_t cfg;
    bool     ready;
    bool     calibrated;

    uint32_t settle_left;
    uint32_t calib_left;
    int64_t  sum;
    int64_t  sumsq;
    uint32_t cnt;

    int32_t  dc_q8;          /* DC en Q8 */
    int      noise_rms;
    int      on_thr, off_thr;

    int32_t  env_q8;         /* envolvente de |x - dc| en Q8 */
    uint32_t hold_samples;
    uint32_t hold_left;
    volatile uint8_t out;

    int      p2p;
    sound_detector_frame_hook_t hook;
    void    *hook_ctx;
} detector_t;

static detector_t s;

static void finish_calibration(void)
{
    int64_t mean = s.sum / (int64_t)s.cnt;
    int64_t var  = s.sumsq / (int64_t)s.cnt - mean * mean;
    if (var < 0) var = 0;
    s.noise_rms = (int)sqrtf((float)var);
    s.dc_q8 = (int32_t)(mean << 8);

    s.on_thr = s.cfg.threshold > 0 ? s.cfg.threshold : s.noise_rms * 4;
    if (s.on_thr < MIN_AUTO_THRESHOLD && s.cfg.threshold <= 0) s.on_thr = MIN_AUTO_THRESHOLD;
    s.off_thr = s.cfg.release_threshold > 0 ? s.cfg.release_threshold : (s.on_thr * 6) / 10;
    if (s.off_thr >= s.on_thr) s.off_thr = s.on_thr - 1;
    if (s.off_thr < 0) s.off_thr = 0;

    s.calibrated = true;
}

esp_err_t sound_detector_init(const sound_detector_cfg_t *cfg)
{
    if (!cfg || cfg->sample_rate_hz == 0) return ESP_ERR_INVALID_ARG;

    sound_detector_frame_hook_t hook = s.hook;
    void *hctx = s.hook_ctx;
    memset(&s, 0, sizeof(s));
    s.hook = hook;
    s.hook_ctx = hctx;
    s.cfg = *cfg;

    if (s.cfg.attack_shift == 0)  s.cfg.attack_shift = 2;
    if (s.cfg.release_shift == 0) s.cfg.release_shift = 8;

    s.hold_samples = (uint32_t)((uint64_t)cfg->hold_ms * cfg->sample_rate_hz / 1000);

    if (cfg->auto_calibrate) {
        s.settle_left = (uint32_t)((uint64_t)SETTLE_MS * cfg->sample_rate_hz / 1000);
        s.calib_left  = (uint32_t)((uint64_t)(cfg->calib_ms ? cfg->calib_ms : 1000)
                                   * cfg->sample_rate_hz / 1000);
        if (s.calib_left == 0) s.calib_left = 1;
    } else {
        s.dc_q8   = cfg->dc_offset << 8;
        s.on_thr  = cfg->threshold > 0 ? cfg->threshold : 100;
        s.off_thr = cfg->release_threshold > 0 ? cfg->release_threshold : (s.on_thr * 6) / 10;
        if (s.off_thr >= s.on_thr) s.off_thr = s.on_thr - 1;
        s.calibrated = true;
    }
    s.ready = true;
    return ESP_OK;
}

uint8_t sound_detector_process(int sample)
{
    if (!s.ready) return 0;

    /* Fase de calibración: salida forzada a 0 */
    if (!s.calibrated) {
        if (s.settle_left) { s.settle_left--; return 0; }
        s.sum   += sample;
        s.sumsq += (int64_t)sample * sample;
        s.cnt++;
        if (--s.calib_left == 0) finish_calibration();
        return 0;
    }

    /* Seguimiento lento del DC solo en silencio */
    if (s.cfg.dc_track_shift && !s.out) {
        s.dc_q8 += (((int32_t)sample << 8) - s.dc_q8) >> s.cfg.dc_track_shift;
    }

    /* Envolvente: ataque rápido, liberación lenta */
    int32_t a_q8 = abs(sample - (s.dc_q8 >> 8)) << 8;
    if (a_q8 > s.env_q8) s.env_q8 += (a_q8 - s.env_q8) >> s.cfg.attack_shift;
    else                 s.env_q8 -= (s.env_q8 - a_q8) >> s.cfg.release_shift;
    int env = s.env_q8 >> 8;

    /* Histéresis + tiempo de mantenimiento */
    if (!s.out) {
        if (env > s.on_thr) { s.out = 1; s.hold_left = s.hold_samples; }
    } else {
        if (env > s.off_thr)      s.hold_left = s.hold_samples;
        else if (s.hold_left > 0) s.hold_left--;
        else                      s.out = 0;
    }
    return s.out;
}

uint8_t sound_detector_process_frame(const uint16_t *samples, size_t n)
{
    if (!s.ready || !samples || n == 0) return 0;

    int mn = 4095, mx = 0;
    for (size_t i = 0; i < n; i++) {
        int x = samples[i];
        if (x < mn) mn = x;
        if (x > mx) mx = x;
        sound_detector_process(x);
    }
    s.p2p = mx - mn;

    if (s.calibrated && s.hook) {
        sound_detector_info_t info;
        sound_detector_get_info(&info);
        s.hook(samples, n, &info, s.hook_ctx);
    }
    return s.out;
}

uint8_t sound_detector_get_output(void)
{
    return s.out;
}

void sound_detector_get_info(sound_detector_info_t *o)
{
    if (!o) return;
    o->dc_offset     = s.dc_q8 >> 8;
    o->noise_rms     = s.noise_rms;
    o->envelope      = s.env_q8 >> 8;
    o->on_threshold  = s.on_thr;
    o->off_threshold = s.off_thr;
    o->peak_to_peak  = s.p2p;
    o->active        = s.out;
    o->calibrated    = s.calibrated;
}

void sound_detector_set_frame_hook(sound_detector_frame_hook_t hook, void *ctx)
{
    s.hook = hook;
    s.hook_ctx = ctx;
}
