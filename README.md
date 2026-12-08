# Scintilla

### So, you wanna build a prosthesis? Make your own robotic prosthesis.

[Español](README.es.md)

Scintilla is an open, right-arm robotic prosthesis (elbow, forearm and hand).

Final integration project for the Sensors and Actuators course. It aims to give people who have lost their right upper limb back some of its movements.

**Degrees of freedom:** elbow flexion · wrist rotation · wrist flexion · grip (single grip type)

**Status:** in development. Goal: a functional prototype tested by the team.

**Tech:** Onshape · 3D printing · KiCad · ESP32-S3 · 2 EMG · 2 IMU · Dynamixel · Python

> ⚠️ Research prototype. Not a medical device.

## Structure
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

## Team
- **Johan Barajas**: Integrator, coordinator, software
- **Camilo Torres**: Mechanical design: forearm / biceps
- **Daniel Puentes**: Electronics: power and sensor reading
- **Karen Corrales**: Mechanical design: wrist
- **Nataly Romero**: IoT and telecommunications

## License
See [LICENSE.md](LICENSE.md)
