# Integrated Control and Power Systems PCB for EMG, IMU, and ServoMotors.

## Universidad Nacional de Colombia - Sensores y Actuadores

## Autor

Daniel Santiago Puentes Villabona 

## Caracteristicas 

- Entrada de 12V para la alimentación de todo el sistema. 
- Circuito de protección contra corriente inversa para 
- Generación de alimentación de 9V y -9V para los sensores EMG.
- Generación de alimentación de 5V para las IMU, MCU, y traductor UART Full_Duplex-Half_Duplex.
- Comunicacion I2C entre las IMU y el MCU.
- Traductor UART Full_Duplex-Half_Duplex para control de motores Dynamixel.

## Requerimientos de Potencia

Los motores dynamixel tienen una corriente de parada de 2A, sin embargo el torque de parada que corresponde a esta corriente no es necesario para la aplicacion, este principio aplica igual para el caso del motor MG90s que su corriente de parada puede alcanzar hasta 1.6A. Para el diseño del sistema de potencia se tomo como referencia aproximadamente la mitad de la corriente de parada de los motores, 1A para todos, siendo 5 motores es necesario dimensionar las pistas y los componentes para que puedan soportar corrientes de hasta 6A teniendo en cuenta el factor de seguridad. Aun así este dimensionamiento puede ser excesivo para la aplicacion, por lo que no se contemplo necesario dimensionar la corriente utilizada por el resto de componentes, aunque esta deberia de ser minima (pero no cero).

El consumo de todos los componentes que necesitan corriente para su funcionamiento se encuentra a continuación:

| Componentes      | Corriente  | Voltaje | Cantidad | Corriente Total  |
|------------------|------------|---------|----------|------------------|
| Dynamixel AX-12A |            | 12      | 3        |                  |
| MG90s            |            | 5       | 1        |                  |
| Sensor EMG       | 5m         | 9/-9    | 2        | 10m              |
| MPU-6050         | 3.9m       | 5       | 2        | 7.8m             |
| ESP32S3          | 51mA       | 5       | 1        | 51m              |
| 74HC241          | 4.5m       | 5       | 1        | 4.5m             |

Con esto se puede hacer el dimensionamiento de una bateria con la que se pueda alimentar el sistema.
###TODO

## Arquitectura del Sistema

<img title="Diagrama de Arquitectura del Sistema" src="./diagrams/Diagrama_de_Arquitectura.png" height="600">

## Esquematico de conexiones

<img title="Diagrama de Arquitectura del Sistema" src="./diagrams/Esquematico.jpg" height="600">

## Diseño PCB

<img title="Diagrama de Arquitectura del Sistema" src="./diagrams/Diseño_PCB.png" height="600">


