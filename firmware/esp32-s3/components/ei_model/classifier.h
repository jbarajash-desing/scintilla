#ifndef CLASSIFIER_H
#define CLASSIFIER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Parámetros fijos extraídos de model_metadata.h (200 Hz, ventana de 500 ms = 100 muestras x 2 canales)
#define CLASSIFIER_RAW_SAMPLES      100
#define CLASSIFIER_CHANNELS         2
#define CLASSIFIER_INPUT_SIZE       (CLASSIFIER_RAW_SAMPLES * CLASSIFIER_CHANNELS)
#define CLASSIFIER_NUM_CLASSES      3

/**
 * Ejecuta una inferencia sobre una ventana completa de 500 ms.
 *
 * @param input_buf   Arreglo de 200 floats intercalados: [emg1_0, emg2_0, emg1_1, emg2_1, ...]
 * @param probs_out   Arreglo de salida de 3 floats en el orden alfabético de Edge Impulse:
 *                    [0] = biceps, [1] = reposo, [2] = triceps
 * @return            0 si la inferencia fue exitosa, código negativo si hubo error.
 */
int classifier_run(const float *input_buf, float probs_out[CLASSIFIER_NUM_CLASSES]);

#ifdef __cplusplus
}
#endif

#endif // CLASSIFIER_H
