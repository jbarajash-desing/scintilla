#include "classifier.h"
#include "edge-impulse-sdk/classifier/ei_run_classifier.h"

// Puntero temporal a la ventana actual para el callback de lectura del SDK
static const float *s_current_window = nullptr;

static int get_signal_data(size_t offset, size_t length, float *out_ptr)
{
    for (size_t i = 0; i < length; i++) {
        out_ptr[i] = s_current_window[offset + i];
    }
    return 0;
}

extern "C" int classifier_run(const float *input_buf, float probs_out[CLASSIFIER_NUM_CLASSES])
{
    if (!input_buf || !probs_out) {
        return -1;
    }

    s_current_window = input_buf;

    signal_t signal;
    signal.total_length = CLASSIFIER_INPUT_SIZE;
    signal.get_data = &get_signal_data;

    ei_impulse_result_t result = { 0 };
    EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);
    if (err != EI_IMPULSE_OK) {
        return -(int)err;
    }

    for (size_t i = 0; i < CLASSIFIER_NUM_CLASSES; i++) {
        probs_out[i] = result.classification[i].value;
    }

    return 0;
}
