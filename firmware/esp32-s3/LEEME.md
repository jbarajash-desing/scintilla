# Prueba con grabaciones (modo REPLAY)

El CSV se queda en el PC. El PC manda las muestras por el cable USB a 200 Hz y la placa las trata
como si las leyera del ADC. Calibración, ventana de 500 ms, modelo, compuerta, intent, motores y
telemetría son los de siempre. En la placa no se guarda nada (solo una cola de 64 muestras).

## Qué cambió en el firmware (carpeta main/)
- `replay.c`, `replay.h` (nuevos): leen las órdenes del PC. `REPLAY_MODE` está en `replay.h`
  (1 = recibe del PC, 0 = firmware normal con ADC).
- `sensors.c`: con REPLAY_MODE devuelve las muestras del PC en vez de leer el ADC.
- `main.c`: el botón virtual del PC se suma al botón físico; con REPLAY_MODE se ignoran
  MOTOR_ID_TEST_MODE y MOTOR_BENCH_MODE (en tu zip MOTOR_ID_TEST_MODE está en 1).
- `CMakeLists.txt`: agrega replay.c.
Copia estos archivos sobre tu proyecto (el resto de main/ es el tuyo sin cambios) y flashea.

## Uso
    pip install pyserial
    python tools/replay_pc.py --puerto COM5 \
        --reposo grabaciones/reposo.csv \
        --mvc-biceps grabaciones/mvc_biceps.csv \
        --mvc-triceps grabaciones/mvc_triceps.csv \
        --prueba grabaciones/sesion1.csv grabaciones/sesion2.csv \
        --esperado biceps triceps \
        --cambiar-articulacion 20 40

- Cierra cualquier monitor serie (idf.py monitor, etc.): el script necesita el puerto.
- Antes de mover motores revisa lo que va a leer: añade `--solo-validar` (no abre el puerto).
- Las grabaciones deben ser ADC crudo (0-4095). El script reconoce `t_ms,emg1,emg2` y otros
  nombres de columna; si no acierta, usa `--col-t --col-emg1 --col-emg2`. Sin columna de tiempo usa
  `--fs` (por defecto 200 Hz). Si el CSV no está a 200 Hz lo remuestrea.
- Cada fase de calibración necesita 6 s (el firmware descarta el primer segundo). Para usar solo
  un tramo de un archivo: `prueba_mvc.csv@3-9` (segundos 3 a 9).
- `--cambiar-articulacion 20 40` pulsa el botón virtual a los 20 s y a los 40 s (CODO -> MUNECA -> PINZA).
- Al final se manda `--cola-reposo` (1.5 s) de reposo para que el codo se detenga y retenga.
- Ctrl+C para la prueba y manda reposo.

## Qué verás
- Pistas de calibración de la placa y, al terminar: `OK: la calibración de la placa coincide con el
  cálculo del PC`. Si no coincide, hubo pérdida de datos o fases cruzadas.
- `replay_out/telemetria_*.csv`: mismo formato que imprime el firmware (sirve para tus scripts).
- `replay_out/mensajes_*.txt`: líneas `# AVISO` / `# FALLO` de los motores.
- Resumen por archivo (porcentaje de estados y comandos; acierto si usas `--esperado`; se omiten
  los primeros 1.2 s de cada archivo, `--descartar`).
- `# REPLAY: ...ticks_sin_dato...`: cuántos ticks de 5 ms la placa no tenía muestra. Debe ser ~0.

## Notas
- Los motores se mueven de verdad: sujeta el brazo y revisa límites de muñeca/pinza antes.
- Si al abrir el puerto la placa se reinicia, no pasa nada: el script espera la pista de calibración.
  Si ya pasó la calibración (placa en marcha), pulsa RESET y vuelve a ejecutar.
- El script lee la consola de la placa por stdin sin bloqueo (USB-Serial-JTAG o UART). Si el PC
  envía y la placa no reacciona, revisa en menuconfig que la consola sea la del puerto que usas.
