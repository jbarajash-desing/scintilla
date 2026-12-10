# Dynamixel AX-12A: prueba con varios motores

- **Fecha:** 2026-12-10
- **Quién:** Johan Barajas
- **Código:** `firmware/hardware-tests/dynamixel-basic/`
- **Placa y pines (Tx / Rx / Tx_Enable):** _completar_
- **Velocidad del bus:** 1 Mbps

## Resultado
- Se asignaron los IDs 2 y 4 a dos motores, uno a la vez.
- Los dos motores se movieron por separado y a la vez sin errores.
- Había un tercer motor que no respondió al cambio de ID. Pendiente de revisar.
- El fallo anterior se debía a la alimentación (fuente insuficiente).

## Salida del monitor serial
```
(pegar aquí)
```

## Pendiente
- Tensión mínima de la fuente durante el movimiento simultáneo.
- Resultado del barrido de velocidad.
- Tercer motor.
