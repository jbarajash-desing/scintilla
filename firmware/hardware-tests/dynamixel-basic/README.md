# Dynamixel basic test

Comprueba el bus half-duplex (74LS241 + BSS138) y mueve un AX-12A.
Después de la búsqueda e identificación hace dos movimientos:
1. Modo posición: ±15° lentos.
2. Modo continuo: gira en ambos sentidos y muestra posición, velocidad y carga. Lo necesita el codo.
3. Con varios motores, los mueve a la vez con una sola trama (Sync Write) y muestra la tensión mínima de la fuente.
4. Barrido: relaciona la orden de velocidad con la velocidad medida.

## Conexiones
| Señal | XIAO ESP32-S3 | Circuito |
|---|---|---|
| Tx | D6 (GPIO43) | pin 11 del 74LS241 |
| Rx | D7 (GPIO44) | net Rx del BSS138 |
| Tx_Enable | D2 (GPIO3) | pines 1 y 19 del 74LS241 |
| 5 V | 5V | pin 20 del 74LS241, R4, R5 |
| 3V3 | 3V3 | R3 y compuerta del BSS138 |
| GND | GND | común con la fuente del motor |

Motor: GND, alimentación de 9 a 12 V desde fuente aparte, y DATA al bus.

## Ajustes
Todo se edita en `main/test_config.h`: pines, lista de IDs (`MOTORES`), velocidad del bus y qué pruebas correr. Supuestos: 1 Mbps y motores sin carga y sujetos.

## Ejecutar
    cd firmware/hardware-tests/dynamixel-basic
    idf.py build flash monitor

Prueba del protocolo sin hardware: `cd test` y `gcc -I../main host_test.c ../main/dxl_proto.c -o host_test && ./host_test`

## Varios motores en el bus
Los dos conectores de cada AX-12A están en paralelo (GND, alimentación y DATA): se conectan en cadena o con un hub.
**Todos los motores nuevos vienen con ID 1.** Si hay dos con el mismo ID, ambos responden a la vez y las lecturas salen corruptas.

1. Deja conectado **un solo** motor.
2. En `main/main.c` pon `CAMBIAR_ID_A` en 2 (luego 3, 4...), compila y ejecuta. El programa detecta el ID actual y asigna el nuevo.
3. Rotula el motor con su ID y su articulación, y desconéctalo.
4. Repite con cada motor. Deja `CAMBIAR_ID_A` en 0 al terminar.
5. Conecta todos y ejecuta la prueba normal. El escaneo debe listar exactamente los IDs asignados.

La fuente debe entregar varios amperios por los picos de arranque; usa un condensador grande (470-1000 µF) cerca de los motores y tierra común con la ESP32.

## Si no responde
Revisar 12 V y GND común, 5 V del 74LS241, que Tx_Enable cambie al enviar (osciloscopio o analizador) y la velocidad del bus (ver nota del BSS138 en `docs/03-design-decisions`).
