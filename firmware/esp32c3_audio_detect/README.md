# esp32c3_audio_detect

Detección básica de sonido (salida 0/1) con ESP32-C3, ADC continuo por DMA y
arquitectura lista para reconocimiento de comandos.

## Cableado (módulo rojo con potenciómetro, tipo KY-038 / LM393)

| Módulo | ESP32-C3 |
|--------|----------|
| `+` / VCC | 3V3 |
| `G` / GND | GND |
| `AO` | GPIO0 (ADC1_CH0) |
| `DO` (opcional) | GPIO4 (poner `AUDIO_DO_GPIO`=4 en menuconfig) |
| Salida digital | GPIO5 (`AUDIO_OUT_GPIO`) |

Alimentar SIEMPRE a 3.3 V (con 5 V, AO puede superar el rango del ADC).

## Notas sobre el módulo

- En estos módulos el potenciómetro normalmente ajusta solo el umbral del
  comparador LM393 (pin DO), no la ganancia de AO. AO es la señal cruda del
  electret: poca amplitud y DC no garantizado en VCC/2.
- Por eso el firmware calibra DC y ruido al arrancar (1 s de silencio) y
  muestra en el log `dc`, `noise`, `p2p`, `env`. Prueba: da una palmada cerca
  y mira si `p2p` sube. Si `p2p` casi no cambia, AO no sirve para esto y
  conviene usar DO o un módulo con preamplificador (MAX4466 / MAX9814).
- Si tu módulo solo tiene 3 pines (VCC, GND, OUT) es solo digital.

## Compilar

```bash
idf.py set-target esp32c3
idf.py menuconfig   # opcional: "Audio detect"
idf.py build
idf.py -p PUERTO flash monitor
```

Pensado para ESP-IDF v5.x.

## Arquitectura

- `mic_adc`: ADC1 CH0, `adc_continuous` (DMA), frames de N muestras a 16 kHz.
- `sound_detector`: calibración, envolvente, histéresis, hold; `process()` por
  muestra y `process_frame()` por frame.
- Reconocimiento de comandos: `sound_detector_set_frame_hook()` recibe cada frame
  junto con la info de envolvente/DC (ver ejemplo comentado en `main.c`).
