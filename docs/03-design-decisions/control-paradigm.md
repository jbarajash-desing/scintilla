# Control paradigm / Paradigma de control

## Decisiones
- Dos señales EMG (bíceps y tríceps) y cuatro articulaciones.
- Una máquina de estados selecciona la articulación (codo, rotación, flexión de muñeca, agarre); la co-contracción cambia al siguiente.
- Bíceps mueve en un sentido y tríceps en el otro, con velocidad proporcional a la fuerza. Sin contracción, el motor mantiene la posición.
- `intent` entrega `{articulación, sentido, velocidad 0-1}`; `actuators` no sabe si viene de umbrales o de Edge Impulse.
- Nivel base por umbrales primero; Edge Impulse después, por la misma interfaz.
- Calibración de unos 10 s al encender: reposo y contracción máxima de cada músculo.

## Codo (PENDIENTE de confirmar)
Con reducción 7:1 y el AX-12A en modo posición (300°), el codo solo cubriría unos 43°. Propuesta: modo continuo, ángulo estimado con la velocidad medida, referencia en un tope mecánico y detección de tope por carga. Alternativa: usar una IMU en el antebrazo.

## Interfaz del bus Dynamixel (revisión del esquema de Daniel)
- La dirección se controla con Tx_Enable y el default es recepción (R2).
- Con el BSS138 y pull-ups de 10 k, 1 Mbps puede ser demasiado rápido. Si hay errores, probar 2.2-4.7 kΩ o bajar la velocidad.
- Verificar en el datasheet el VIH de la entrada DATA del AX-12A frente al VOH del 74LS241; una versión 74HCT241 tiene la misma distribución de pines.
