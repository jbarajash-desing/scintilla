#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "board_pins.h"
#include "sensors.h"
#include "classifier.h"
#include "intent.h"
#include "telemetry.h"
#include "calibracion.h"
#include "actuators.h"
#include "replay.h"
#include "modes.h"
#include "show.h"

#define SAMPLE_PERIOD_MS        5       // 200 Hz
#define SAMPLE_PERIOD_US        (SAMPLE_PERIOD_MS * 1000)
#define SLIDE_STEP_SAMPLES      20      // 20 muestras * 5 ms = 100 ms por inferencia
#define DEBOUNCE_TICKS          6       // 6 * 5 ms = 30 ms antirrebote
// El modo de arranque (en vivo, show, calibracion, tests...) se elige en modes.h (APP_MODE).
// Actividad minima (media de la ventana, 100 = contraccion maxima) para aceptar
// biceps o triceps. Subelo si hay falsas activaciones; bajalo si cuesta activar.
#define UMBRAL_ACTIVIDAD 18.0f

#if REPLAY_MODE && RAW_ADC_MODE
#error "REPLAY_MODE y RAW_ADC_MODE no se pueden usar a la vez"
#endif

static const char *TAG = "scintilla";
static TaskHandle_t s_sampler_task;

static void sample_tick_cb(void *arg)
{
    (void)arg;
    xTaskNotifyGive(s_sampler_task);
}

static void joint_switch_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_JOINT_SELECT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE, // Pull-down interno activo
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
}

// Detecta flanco de subida (0 -> 1) con antirrebote.
// Devuelve true una unica vez por cada transicion 0 -> 1.
static bool joint_switch_rising_edge(void)
{
#if REPLAY_MODE
    if (replay_take_button()) {
        return true;                    // boton virtual enviado desde el PC
    }
#endif
    static int s_stable_level = 0;
    static int s_last_raw = 0;
    static int s_debounce_cnt = 0;

    int raw = gpio_get_level(PIN_JOINT_SELECT);
    if (raw != s_last_raw) {
        s_last_raw = raw;
        s_debounce_cnt = 0;
    } else if (raw != s_stable_level) {
        s_debounce_cnt++;
        if (s_debounce_cnt >= DEBOUNCE_TICKS) {
            s_stable_level = raw;
            s_debounce_cnt = 0;
            if (s_stable_level == 1) {
                return true; // Flanco 0 -> 1 confirmado
            }
        }
    }
    return false;
}

// Compuerta de ruido: sin amplitud suficiente en su canal, la ventana cuenta como reposo
static void aplicar_compuerta(const float *ventana, float probs[CLASSIFIER_NUM_CLASSES])
{
    float media[2] = {0};
    for (int i = 0; i < CLASSIFIER_INPUT_SIZE; i++) {
        media[i % 2] += ventana[i] / (CLASSIFIER_INPUT_SIZE / 2);
    }
    // probs: [0]=biceps, [1]=reposo, [2]=triceps
    bool falso_biceps = probs[0] > probs[1] && probs[0] >= probs[2] && media[0] < UMBRAL_ACTIVIDAD;
    bool falso_triceps = probs[2] > probs[1] && probs[2] > probs[0] && media[1] < UMBRAL_ACTIVIDAD;
    if (falso_biceps || falso_triceps) {
        probs[0] = 0.0f;
        probs[1] = 1.0f;
        probs[2] = 0.0f;
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(sensors_init());
    joint_switch_init();
    ESP_ERROR_CHECK(actuators_init());

#if APP_MODE == MODE_SHOW
    // Demo por guion: ver show.c (no retorna)
    show_run(joint_switch_rising_edge);
#endif

#if APP_MODE == MODE_CALIB
    // Medir limites: muneca/pinza sin torque, se imprimen sus posiciones.
    // El boton fija la lectura (imprime los limites sugeridos) y reinicia min/max.
    actuators_free_start();
    while (1) {
        if (joint_switch_rising_edge()) actuators_free_mark();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
#endif

#if MOTOR_ID_TEST_MODE && !REPLAY_MODE
    // Identificacion de motores: uno a la vez, avanzando con el boton (ver motors_config.h)
    {
        static const char *const nombres[JOINT_COUNT] = { "CODO", "MUNECA", "PINZA" };
        printf("# TEST DE IDENTIFICACION: sujeta el brazo. Cada prueba empieza al pulsar el boton\n");
        while (1) {
            for (int j = 0; j < JOINT_COUNT; j++) {
                if (MOTOR_ID_TEST_ONLY >= 0 && j != MOTOR_ID_TEST_ONLY) continue;
                printf("# >>> Pulsa el boton para probar %s\n", nombres[j]);
                while (!joint_switch_rising_edge()) vTaskDelay(pdMS_TO_TICKS(10));
                actuators_id_test((joint_t)j);
            }
            printf("# Ciclo completo. Se repite desde el primer motor\n");
        }
    }
#endif

#if MOTOR_BENCH_MODE && !REPLAY_MODE
    // Prueba de banco: mueve cada articulacion sin EMG (ver motors_config.h)
    actuators_bench();
    while (1) vTaskDelay(pdMS_TO_TICKS(1000));
#endif

    actuators_buzz_joint(JOINT_ELBOW); // Indica que arranca en CODO

#if RAW_ADC_MODE
    printf("t_ms,emg1,emg2\n");
#else
    intent_config_t intent_cfg;
    intent_config_default(&intent_cfg);
    intent_init(&intent_cfg);

    telemetry_init();
#endif

#if REPLAY_MODE
    replay_init();
#endif

    s_sampler_task = xTaskGetCurrentTaskHandle();

    const esp_timer_create_args_t timer_args = {
        .callback = sample_tick_cb,
        .name = "emg_tick",
        .dispatch_method = ESP_TIMER_TASK,
    };
    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, SAMPLE_PERIOD_US));

#if !RAW_ADC_MODE
    // Ventana deslizante de 100 muestras x 2 canales = 200 floats (500 ms @ 200 Hz)
    float window_buf[CLASSIFIER_INPUT_SIZE] = {0};
    size_t samples_collected = 0;
    size_t stride_counter = 0;
#endif

    joint_t current_joint = JOINT_ELBOW;
    sensor_frame_t frame = {0};
    int64_t tick = 0;

#if !RAW_ADC_MODE
    calibracion_ejecutar(joint_switch_rising_edge);
#endif

    while (1) {
        uint32_t pending = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        tick += pending;
        if (pending > 1) {
            ESP_LOGW(TAG, "muestras perdidas: %lu", (unsigned long)(pending - 1));
        }

        frame.timestamp_ms = tick * SAMPLE_PERIOD_MS;

        // 1. Revisar cambio de articulacion (flanco 0 -> 1 en GPIO5)
        if (joint_switch_rising_edge()) {
            current_joint = (joint_t)((current_joint + 1) % JOINT_COUNT);
#if !RAW_ADC_MODE
            intent_init(&intent_cfg);        // la nueva articulacion arranca en reposo
#endif
            actuators_buzz_joint(current_joint);
        }

        // 2. Leer ADC
        if (sensors_read(&frame) == ESP_OK) {
#if RAW_ADC_MODE
            printf("%lld,%d,%d\n", (long long)frame.timestamp_ms,
                   frame.emg_bicep, frame.emg_tricep);
#if RAW_MOTOR_TEST
            if (tick % 20 == 0) {            // cada 100 ms, como en el modo normal
                int fase = (int)((tick / 200) % 3);
                actuators_step(current_joint,
                               fase == 0 ? INTENT_CMD_MOVE_POS :
                               fase == 1 ? INTENT_CMD_MOVE_NEG : INTENT_CMD_NONE);
            }
#endif
#else
            // Desplazar la ventana de 500 ms (1 muestra antigua fuera, 1 nueva dentro)
            memmove(window_buf, &window_buf[2], (CLASSIFIER_INPUT_SIZE - 2) * sizeof(float));
            window_buf[CLASSIFIER_INPUT_SIZE - 2] = calibracion_normalizar(frame.emg_bicep, 0);
            window_buf[CLASSIFIER_INPUT_SIZE - 1] = calibracion_normalizar(frame.emg_tricep, 1);

            if (samples_collected < CLASSIFIER_RAW_SAMPLES) {
                samples_collected++;
            }
            stride_counter++;

            // 3. Cada 100 ms (20 muestras), una vez llena la primera ventana de 500 ms
            if (samples_collected >= CLASSIFIER_RAW_SAMPLES && stride_counter >= SLIDE_STEP_SAMPLES) {
                stride_counter = 0;

                float ei_probs[CLASSIFIER_NUM_CLASSES] = {0};
                int err = classifier_run(window_buf, ei_probs);
                if (err == 0) {
                    aplicar_compuerta(window_buf, ei_probs);
                    intent_cmd_t cmd = intent_update_ei(ei_probs);
                    actuators_step(current_joint, cmd);
                    telemetry_send_frame(frame.timestamp_ms,
                                         ei_probs,
                                         intent_active(),
                                         cmd,
                                         current_joint);
                } else {
                    ESP_LOGE(TAG, "Error en classifier_run: %d", err);
                }
            }
#endif
        }
    }
}
