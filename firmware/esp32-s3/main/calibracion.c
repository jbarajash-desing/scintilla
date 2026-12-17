#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensors.h"
#include "calibracion.h"

#define N_CAL   1000    // 5 s a 200 Hz
#define N_MEDIA 50      // media movil de 250 ms

static float s_buf[2][N_CAL];
static float s_ord[N_CAL];
static float s_base[2], s_escala[2];

static int cmp(const void *a, const void *b)
{
    float d = *(const float *)a - *(const float *)b;
    return (d > 0) - (d < 0);
}

static float percentil(const float *x, int n, float p)
{
    for (int i = 0; i < n; i++) s_ord[i] = x[i];
    qsort(s_ord, n, sizeof(float), cmp);
    return s_ord[(int)(p * (n - 1) + 0.5f)];
}

static float p95_suavizado(const float *x)
{
    static float ma[N_CAL];
    float suma = 0;
    int n = 0;
    for (int i = 0; i < N_CAL; i++) {
        suma += x[i];
        if (i >= N_MEDIA) suma -= x[i - N_MEDIA];
        if (i >= N_MEDIA - 1) ma[n++] = suma / N_MEDIA;
    }
    return percentil(ma, n, 0.95f);
}

static void grabar(bool (*boton)(void), const char *instruccion)
{
    int espera = 0;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (boton()) break;
        if (espera++ % 400 == 0) printf("# %s y pulsa el boton\n", instruccion);
    }
    printf("# Grabando 6 s: %s\n", instruccion);

    sensor_frame_t f = {0};
    int i = -200;               // 1 s para acomodarse
    while (i < N_CAL) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (sensors_read(&f) != ESP_OK) continue;
        if (i >= 0) {
            s_buf[0][i] = f.emg_bicep;
            s_buf[1][i] = f.emg_tricep;
        }
        i++;
    }
}

// Durante la contraccion de un musculo debe subir mas su canal que el otro
static void revisar_cruce(int canal)
{
    float subida = p95_suavizado(s_buf[canal]) - s_base[canal];
    float otra = p95_suavizado(s_buf[1 - canal]) - s_base[1 - canal];
    if (otra > subida) {
        printf("# AVISO: subio mas el otro canal (%.0f vs %.0f). Revisa los cables y repite.\n",
               otra, subida);
    }
}

static float escala_desde(float p95, int canal)
{
    return fmaxf(p95 - s_base[canal], 10.0f);
}

void calibracion_ejecutar(bool (*boton)(void))
{
    grabar(boton, "REPOSO: relaja el brazo");
    for (int c = 0; c < 2; c++) {
        s_base[c] = percentil(s_buf[c], N_CAL, 0.50f);
        s_escala[c] = escala_desde(p95_suavizado(s_buf[c]), c);
    }
#if NORM_MVC
    grabar(boton, "BICEPS: contraccion maxima");
    s_escala[0] = escala_desde(p95_suavizado(s_buf[0]), 0);
    revisar_cruce(0);
    grabar(boton, "TRICEPS: contraccion maxima");
    s_escala[1] = escala_desde(p95_suavizado(s_buf[1]), 1);
    revisar_cruce(1);
    for (int c = 0; c < 2; c++) s_escala[c] = fmaxf(s_escala[c], ESCALA_MIN);
#endif
    printf("# Calibrado. base=(%.0f, %.0f) escala=(%.0f, %.0f)\n",
           s_base[0], s_base[1], s_escala[0], s_escala[1]);
}

float calibracion_normalizar(int crudo, int canal)
{
    float x = fmaxf(0.0f, crudo - s_base[canal]);
    return roundf(100.0f * x / s_escala[canal]);
}
