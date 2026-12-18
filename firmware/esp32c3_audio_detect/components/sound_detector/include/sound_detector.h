#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    int      threshold;          /* envolvente para pasar a 1. 0 = automático (tras calibrar) */
    int      release_threshold;  /* envolvente para volver a 0. 0 = 60% de threshold (histéresis) */
    int      dc_offset;          /* nivel DC inicial; se usa tal cual si auto_calibrate = false */
    bool     auto_calibrate;     /* medir DC y ruido en silencio al arrancar */
    uint32_t sample_rate_hz;     /* necesario para convertir ms a muestras */
    uint32_t calib_ms;           /* duración de la calibración (p. ej. 1000) */
    uint32_t hold_ms;            /* tiempo mínimo en 1 tras el último sonido */
    uint8_t  attack_shift;       /* envolvente: subida rápida (p. ej. 2) */
    uint8_t  release_shift;      /* envolvente: bajada lenta (p. ej. 8) */
    uint8_t  dc_track_shift;     /* seguimiento lento del DC en silencio (0 = desactivado, p. ej. 15) */
} sound_detector_cfg_t;

typedef struct {
    int     dc_offset;
    int     noise_rms;      /* ruido medido en la calibración */
    int     envelope;       /* envolvente actual */
    int     on_threshold;
    int     off_threshold;
    int     peak_to_peak;   /* del último frame procesado */
    uint8_t active;         /* salida actual */
    bool    calibrated;
} sound_detector_info_t;

/* Hook de frame: punto de enganche para reconocimiento de comandos.
 * Se invoca desde sound_detector_process_frame() una vez calibrado. */
typedef void (*sound_detector_frame_hook_t)(const uint16_t *samples, size_t n,
                                            const sound_detector_info_t *info,
                                            void *ctx);

esp_err_t sound_detector_init(const sound_detector_cfg_t *cfg);

/* Procesa una muestra. Devuelve 1 si hay sonido, 0 si no. */
uint8_t sound_detector_process(int sample);

/* Procesa un frame completo (usa la misma lógica por muestra) y devuelve la salida final. */
uint8_t sound_detector_process_frame(const uint16_t *samples, size_t n);


uint8_t sound_detector_get_output(void);
void    sound_detector_get_info(sound_detector_info_t *out);
void    sound_detector_set_frame_hook(sound_detector_frame_hook_t hook, void *ctx);
