# Selección de motores / Motor selection

**Motor:** Dynamixel AX-12A, 12 V (stall 1.5 N·m, 59 rpm; carga estable <= 0.30 N·m).
**Carga máxima de diseño:** 50 g, fijada por la flexión de muñeca sin reducción (mano supuesta de 250 g a 85 mm, FS 1.2).

| Articulación | Reducción | Torque estático requerido (FS 1.2) | Torque estable ideal | Velocidad sin carga |
|---|---|---|---|---|
| Codo | 7:1 (engranajes en resina) | 1.41 N·m | 2.10 N·m | 8.4 rpm |
| Flexión de muñeca | 1:1 | 0.30 N·m | 0.30 N·m (sin margen adicional) | 59 rpm |
| Rotación de muñeca | 1:1 | ver notebook | 0.30 N·m | 59 rpm |

**Limitaciones:** velocidad menor que la humana medida; eficiencia de los engranajes sin medir; el agarre está pendiente de análisis.

**EN:** Design payload is 50 g, limited by direct-drive wrist flexion. The elbow uses a 7:1 resin gearbox and runs at reduced speed. Gear efficiency is not yet measured and the grip motor is not yet analyzed.
