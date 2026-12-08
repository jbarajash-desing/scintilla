# ✨ Scintilla

### ¿Quieres construir una prótesis? Haz tu propia prótesis robótica.

🌎 [English](README.md)

Scintilla es una prótesis robótica abierta del brazo derecho (codo, antebrazo y mano).

Proyecto final de integración de la materia Sensores y Actuadores. Busca devolver a personas que perdieron la extremidad superior derecha parte de sus movimientos.

**Grados de libertad:** flexión de codo · rotación de muñeca · flexión de muñeca · agarre (un solo tipo)

**Estado:** en desarrollo. Meta: un prototipo funcional probado por el equipo.

**Tecnologías:** Onshape · impresión 3D · KiCad · ESP32-S3 · 2 EMG · 2 IMU · Dynamixel · Python

> ⚠️ Prototipo de investigación. No es un dispositivo médico.

## Estructura
| Folder | Content / Contenido |
|---|---|
| `docs/` | Documentation / Documentación |
| `analysis/` | Torque, power, motors / Torque, potencia, motores |
| `hardware/` | CAD, PCB, BOM |
| `firmware/` | ESP32-S3 |
| `software/` | Python tools |
| `ml/` | EMG machine learning |
| `tests/` | Testing / Pruebas |
| `media/` | Photos and videos |
| `future/` | ROS |

## Equipo
- **Johan Barajas**: Integrador, coordinador, software
- **Camilo Torres**: Modelado mecánico: antebrazo / bíceps
- **Daniel Puentes**: Electrónica: potencia y lectura de sensores
- **Karen Corrales**: Modelado mecánico: muñeca
- **Nataly Romero**: IoT y telecomunicaciones

## Licencia
Ver [LICENSE.md](LICENSE.md)
