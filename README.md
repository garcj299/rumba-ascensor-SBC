# Rumba Ascensor: coordinación segura entre robots y ascensores

**Sistemas Basados en Computador (SBC) · Grado en Ingeniería de Computadores**  
ETSI Sistemas Informáticos · Universidad Politécnica de Madrid

## 1. Grupo: SBC26M09

**Espacio de trabajo:** [SharePoint SBC26M09](https://upm365.sharepoint.com/sites/SBC26M09)

| Miembro | Nombre y apellidos |
| --- | --- |
| 1 | Biao Luo Yu |
| 2 | José María García Galindo |
| 3 | Lu En Fan Guo |

## 2. Objetivo del proyecto

Conseguir que un robot móvil de servicio (limpieza o reparto en hospitales, oficinas o residencias) use un ascensor **sin modificarlo**. Tocar la maniobra del ascensor o poner sensores en la cabina incumple la Directiva 2014/33/UE y obliga a recertificarlo, así que toda la lógica va en un ESP32 dentro del robot.

El robot confirma dónde está con dos etiquetas RFID (una en la puerta exterior y otra dentro de la cabina), comprueba con un sensor infrarrojo que no haya nadie antes de entrar y de salir, y avisa por pantalla, zumbador y Telegram. Las órdenes y la supervisión van por un dashboard de ThingsBoard.

**Alcance del prototipo:** no lleva motores, así que los desplazamientos los hace una persona. El ascensor tampoco existe: la llamada, la solicitud de destino y la llegada son mensajes, y el piso lo lleva el propio firmware. El planteamiento inicial está en el [anteproyecto](Anteproyecto%20SBC25_M09.pdf).

## 3. Prototipo final

<img src="docs/img/prototipo.jpg" alt="Montaje real del prototipo sobre protoboard" width="480">

*Arriba, zumbador, sensor FC-51 y pantalla OLED; en el centro, el ESP32; abajo a la derecha, el lector RC522.*

## 4. Lista de componentes (Bill of Materials, BOM)

| Componente / modelo | Fabricante | Ref. fabricante | Cantidad | Función | Proveedor |
| --- | --- | --- | ---: | --- | --- |
| ESP32 DevKit-C (ESP32-WROOM-32) | AZ-Delivery | ND | 1 | Procesamiento y comunicaciones | Inventario SBC |
| Lector RFID-RC522 (MFRC522, 13,56 MHz) | ND (chip de NXP) | MFRC522 | 1 | Leer las etiquetas de las puertas (SPI) | Inventario SBC |
| Etiqueta RFID pasiva, 13,56 MHz | ND | ND | 2 | Marcar la puerta exterior y el interior de la cabina | Inventario SBC |
| Sensor infrarrojo de obstáculos FC-51 | ND | OKY3127 | 1 | Ver la puerta, la cabina y la salida (digital) | Inventario SBC |
| Pantalla OLED SSD1306, 128×64 | ND | ND | 1 | Estado del robot y del viaje (I²C) | Inventario SBC |
| Zumbador magnético activo | KEPO | KPMB-G2303L | 1 | Avisos sonoros (digital) | Inventario SBC |
| Protoboard | ND | ND | 1 | Montaje y conexiones | Inventario SBC |
| Cables Dupont | ND | ND | ND | Interconexión | Inventario SBC |

ND = no disponible. Hojas de datos en [`docs/datasheets/`](docs/datasheets/).

## 5. Arquitectura del sistema (SysML)

### 5.1. Diagrama de definición de bloques (BDD)

![BDD del sistema](docs/img/sysml-bdd.svg)

El sistema son un robot y dos etiquetas pasivas. El ascensor no forma parte de él: no se le añade nada que necesite alimentación o conexión.

### 5.2. Diagrama de bloques internos (IBD)

![Interfaces del sistema](docs/img/sysml-ibd.svg)

El ESP32 habla solo con ThingsBoard, por HTTP. Telegram recibe los avisos a través de una regla de ThingsBoard, no directamente del ESP32.

### 5.3. Arquitectura lógica del firmware

![Módulos del firmware](docs/img/sysml-firmware.svg)

Cada función va en su propia tarea de FreeRTOS. La misión avanza cada 50 ms con las lecturas del sensor y del lector. El [diagrama de dependencias](docs/img/dependencias.png) detalla las librerías y los componentes de ESP-IDF, y el [manual técnico](docs/manual-tecnico.md#estructura), qué hace cada fichero.

### 5.4. Máquina de estados de la misión

![Máquina de estados de la misión](docs/img/flujo.png)

El FC-51 hace dos papeles: tapado significa «puerta cerrada» o «hay alguien», según el estado. Código en [`main/mission_fsm.c`](main/mission_fsm.c).

### 5.5. Parámetros técnicos del firmware

| Parámetro | Valor configurado | Referencia |
| --- | --- | --- |
| ESP-IDF | 6.1 | [Sección 11](#11-versiones-de-software-y-librerías) |
| Versión del firmware | 1.0.1 | [firmware.txt](firmware.txt) |
| Periodo de la telemetría | 5 s al arrancar; 1-60 s desde ThingsBoard | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Paso de la máquina de estados | 50 ms | [mission.c](main/mission.c) |
| Inspección de la cabina | 6 s libre | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Espera con la cabina ocupada | 15 s | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Viaje simulado | 2,5 s por piso | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Pisos | 0 a 9 | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Intentos antes de un bloqueo | 3 | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Obstáculo en la salida que cuenta como intento | 5 s seguidos | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Tiempo máximo sin avanzar | 60 s | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Frecuencia de la CPU | 80-160 MHz, según la carga | [power.c](main/power.c) |
| Modo ahorro | Tras 60 s sin órdenes | [Kconfig.projbuild](main/Kconfig.projbuild) |
| Particiones OTA | `ota_0`, `ota_1` (1856 KiB cada una) | [partitions.csv](partitions.csv) |

## 6. Diseño electrónico y conexiones

### 6.1. Circuito esquemático

![Esquema de conexiones del ESP32 y los módulos](docs/img/esquema.jpg)

**Herramienta:** Cirkit Designer IDE

Todo se alimenta a 3,3 V desde el ESP32. El esquema dibuja una placa ESP32 de otro modelo: los GPIO son los mismos, pero en la placa real cambia la posición de los pines. Guíate por los números de GPIO.

### 6.2. Pinout de conexiones

| Pin ESP32 | Componente | Pin periférico | Señal / función |
| --- | --- | --- | --- |
| GPIO21 | OLED SSD1306 | SDA | I²C: datos |
| GPIO22 | OLED SSD1306 | SCL | I²C: reloj |
| GPIO18 | RC522 | SCK | SPI: reloj |
| GPIO19 | RC522 | MISO | SPI: datos hacia el ESP32 |
| GPIO23 | RC522 | MOSI | SPI: datos hacia el lector |
| GPIO5 | RC522 | SDA (CS) | SPI: selección del lector |
| GPIO4 | RC522 | RST | Reinicio y apagado del lector |
| GPIO27 | FC-51 | OUT | Obstáculo (nivel bajo = detectado) |
| GPIO25 | Zumbador | + | Encendido del zumbador |
| 3V3 | OLED, RC522, FC-51 | VCC / 3.3V | Alimentación. El RC522 se daña a 5 V |
| GND | Todos | GND / − | Masa común |

El pin IRQ del RC522 queda sin conectar. Más detalles en [`PINES.md`](PINES.md).

## 7. Casos de uso y vídeos demostrativos

**🎬 [Vídeo general del proyecto en SharePoint](https://upm365.sharepoint.com/:f:/s/SBC26M09/IgB8BWE2cZKpR787hUXnJz0zAfeS0z5wYx3SE4GpWLy1J1A?e=FL4xhi)**

El vídeo muestra los casos más relevantes del proyecto, con el viaje completo (CU-04) como función principal. La tabla indica el minuto de cada uno; el resto están implementados, pero no salen en el vídeo.

| ID | Caso de uso | Acción del usuario o evento | Resultado esperado | Vídeo (MM:SS) | Evidencia visual |
| --- | --- | --- | --- | :---: | --- |
| CU-01 | Configurar la WiFi | Sin red conocida, conectarse al punto de acceso `espXXXX`, abrir `http://192.168.4.1`, elegir red y escribir la contraseña | Guarda la red, reinicia y se conecta a ella | — | No incluido en el vídeo; [captura del portal](#81-punto-de-acceso-y-configuración) |
| CU-02 | Supervisar el robot | Abrir el dashboard y cambiar el periodo de envío | Se ven estado, pisos y último aviso; el envío cambia de ritmo al momento | desde 00:39 | Dashboard |
| CU-03 | Iniciar la misión | Pulsar **Iniciar misión** | Pasa de `INACTIVO` a `REPOSO` en el piso 0, con un pitido | desde 00:39 | Dashboard y OLED |
| CU-04 | Viajar a otro piso | Pulsar **Ir a piso** y completar el recorrido con las dos etiquetas y la puerta | Llama, inspecciona, entra, viaja y sale; termina en `REPOSO` en el piso pedido | 00:52–02:11 | Etiquetas RFID, sensor infrarrojo, zumbador y OLED |
| CU-05 | Recibir avisos en Telegram | Cualquier cambio de estado durante un viaje | Llega un mensaje por cada estado y por cada comunicación con el ascensor | — | No incluido en el vídeo; [captura del chat](#83-telegram) |
| CU-06 | Encontrar la cabina ocupada | Tapar el sensor durante la inspección | No entra, pita, espera 15 s y vuelve a llamar | 02:33–02:59 | Prototipo y OLED |
| CU-07 | Encontrar a alguien en la salida | Tapar el sensor menos de 5 s al salir | Pita y espera; al despejarse, sale | — | No incluido en el vídeo |
| CU-08 | Bloqueo al entrar | Cabina ocupada tres veces, en un piso distinto del 0 | Aborta el viaje y llama al ascensor para volver a la base (piso 0) | 02:33–02:59 | Prototipo y OLED |
| CU-09 | Bloqueo al salir | Sensor tapado 15 s seguidos, en un piso distinto del 0 | Sigue en la cabina, espera la etiqueta interior y vuelve al piso 0 | — | No incluido en el vídeo |
| CU-10 | Pausar, reanudar y cancelar | Pulsar esos botones durante un viaje | El viaje se congela y sigue donde estaba; al cancelar, `REPOSO` | — | No incluido en el vídeo |
| CU-11 | Rechazar una orden no válida | Pedir el piso actual, uno fuera de rango o un viaje con otro en curso | No hace nada y el dashboard enseña el motivo | — | No incluido en el vídeo |
| CU-12 | Actualizar el firmware (OTA) | Asignar una versión nueva en ThingsBoard y pulsar **Comprobar firmware** | Descarga, instala, reinicia y confirma la versión nueva | — | No incluido en el vídeo |
| CU-13 | Ahorrar energía | Esperar 1 minuto sin órdenes | Apaga pantalla y lector; cualquier orden lo despierta | desde 00:00 | OLED |
| CU-14 | Registrar las etiquetas | Acercar dos etiquetas con la memoria vacía | Guarda la primera como exterior y la segunda como interior | — | No incluido en el vídeo |
| CU-15 | Abortar por tiempo | No hacer nada durante 60 s en un estado que espera | Aborta el viaje y vuelve a `REPOSO` | — | No incluido en el vídeo |

## 8. EVIDENCIAS sobre implementación de los retos de la asignatura

| Funcionalidad | ¿Implementado? | Descripción / evidencia |
| --- | :---: | --- |
| Sensores | Sí | Infrarrojo FC-51 y lector RFID RC522 (CU-04, CU-06, CU-14) |
| Actuadores | Sí | Zumbador con 4 patrones de pitidos y pantalla OLED (CU-04, CU-07). Sin motores |
| Plataforma IoT | Sí | ThingsBoard Cloud por HTTP (CU-02) |
| ↳ Paneles de monitorización de datos | Sí | Dashboard con estado, pisos, avisos y botones de órdenes (CU-02, CU-03) |
| ↳ Alarmas y reglas | Sí (reglas) | Una rule chain filtra los avisos y los manda a Telegram (CU-05). No usa el sistema de alarmas de ThingsBoard |
| Punto de acceso para configurar Wi-Fi y/u otros parámetros | Sí | Portal web que busca redes y guarda la elegida (CU-01) |
| Telegram unidireccional | Sí | Avisos de la misión, de los bloqueos y del modo ahorro (CU-05) |
| Telegram bidireccional | No | Decisión de diseño: las órdenes van por el dashboard de ThingsBoard |
| Bluetooth | No | No se utiliza |
| Actualización remota de firmware (OTA) | Sí | Al arrancar, a diario y con un botón (CU-12) |
| Estrategias de ahorro de consumo | Sí | CPU de frecuencia variable, WiFi en modem sleep y modo ahorro (CU-13) |

### 8.0. Trazabilidad de los retos en el código fuente

| Funcionalidad | Implementación documentada | Evidencia |
| --- | --- | --- |
| Sensor infrarrojo | [Lectura](main/ir_sensor.c), [antirrebote](main/ir_debounce.c) | CU-04, CU-06, CU-07 |
| Lector RFID | [Lector](main/rfid.c), [etiquetas](main/rfid_tags.c) | CU-04, CU-14 |
| Actuadores | [Zumbador](main/buzzer.c), [patrones](main/buzzer_pattern.c), [pantalla](main/display.c), [textos](main/ui.c) | CU-04, CU-07 |
| Misión | [Máquina de estados](main/mission_fsm.c), [tarea](main/mission.c) | CU-03 a CU-11, CU-15 |
| IoT | [Telemetría](main/telemetry.c), [envío HTTP](main/tb_http.c), [atributos](main/tb_attr.c), [órdenes RPC](main/tb_rpc.c) | CU-02, CU-03, CU-10 |
| Access Point | [WiFi](main/wifi_manager.c), [portal web](main/web_portal.c), [fichero de credenciales](main/cred_store.c) | CU-01 |
| Telegram unidireccional | [Avisos](main/notify.c) y rule chain externa en ThingsBoard | CU-05 |
| OTA | [Descarga e instalación](main/ota.c), [hora por SNTP](main/time_sync.c), [particiones](partitions.csv) | CU-12 |
| Bajo consumo | [Gestión de energía](main/power.c) | CU-13 |

### 8.1. Punto de acceso y configuración

<img src="docs/img/portal-ap.jpg" alt="Portal web del ESP32 para elegir la red WiFi" width="720">

Si el ESP32 no tiene red guardada o no consigue conectarse, crea el punto de acceso abierto `espXXXX`. En `http://192.168.4.1` se elige una red, se escribe su contraseña y el ESP32 la guarda en `wifi.txt` (partición SPIFFS) y reinicia.

### 8.2. Plataforma IoT: paneles y reglas

![Dashboard de ThingsBoard con el robot en reposo y en modo ahorro](docs/img/dashboard.jpg)

La tarjeta principal enseña el estado, el piso actual y el de destino, la pausa y el último aviso. Sus botones mandan las órdenes y muestran la respuesta del ESP32: Iniciar misión, Pausar/Reanudar, Cancelar misión e Ir a piso. Alrededor están la versión instalada, el estado de la OTA, la prueba del zumbador y el periodo de envío.

En la captura, el periodo elegido es de 5 s, pero el actual es de 60 s porque el robot está en modo ahorro.

Los avisos llegan a Telegram con dos rule chains. La principal guarda la telemetría y además la pasa a `Telegram Mision`:

![Rule chain principal de ThingsBoard](docs/img/rule-chain-root.jpg)

`Telegram Mision` deja pasar solo la telemetría que lleva un `mensaje`, le da formato y la envía a la API de Telegram:

![Rule chain Telegram Mision](docs/img/rule-chain-telegram.jpg)

Cómo montarlas: [manual técnico](docs/manual-tecnico.md#en-thingsboard-2).

### 8.3. Telegram

![Avisos del robot en Telegram durante un viaje del piso 0 al 3](docs/img/telegram.jpg)

El bot es solo de salida. Manda un mensaje por cada estado y por cada comunicación con el ascensor. La captura es de un viaje del piso 0 al 3.

### 8.4. Actualización remota del firmware (OTA)

| Característica | Implementación |
| --- | --- |
| Plataforma de alojamiento del binario | ThingsBoard (repositorio *OTA updates*) |
| URL o repositorio del firmware | `http://eu.thingsboard.cloud/api/v1/<token>/firmware` |
| Protocolo de descarga | HTTP |
| Actualización automática periódica | Sí |
| Frecuencia u horario de comprobación | Todos los días a las 12:05, hora de Madrid (`hora_ota` en [firmware.txt](firmware.txt)) |
| Actualización automática por evento | Sí: en cada arranque con WiFi |
| Actualización manual por el usuario | Sí |
| Mecanismo de activación manual | Botón **Comprobar firmware** del dashboard de ThingsBoard |
| Control de versiones | `version=` en [firmware.txt](firmware.txt), comparada con la versión asignada en ThingsBoard |

**Política de actualización:**

El ESP32 pregunta a ThingsBoard qué versión tiene asignada. Si es distinta de la suya, la descarga en la partición OTA libre y comprueba el tamaño, la imagen, el proyecto y la versión antes de reiniciar con ella. Si algo falla, sigue con el firmware actual. Como compara «distinta» y no «mayor», también permite volver a una versión anterior. El progreso se ve en ThingsBoard con la clave `fw_state`.

- [Implementación de la actualización OTA](main/ota.c)
- Vídeo demostrativo: no incluido

### 8.5. Política de ahorro energético

El robot tiene que atender órdenes en cualquier momento, así que no usa *deep sleep*. El ahorro va en dos niveles:

- **Siempre:** la CPU baja de 160 a 80 MHz cuando no tiene trabajo y la radio WiFi duerme entre balizas del router (*modem sleep*).
- **Modo ahorro,** tras 1 minuto sin órdenes y sin viaje en curso: apaga la OLED, deja el lector RC522 en *hard power-down*, deja de leer el FC-51 y manda la telemetría cada 60 s. Cualquier orden del dashboard lo despierta.

El consumo no se ha medido.

## 9. Limitaciones y aspectos de mejora

| Limitación / mejora | Impacto | Mejora propuesta |
| --- | --- | --- |
| La comunicación con el ascensor es simulada | El piso y la llegada se suponen, no se comprueban | Integrarla con un ascensor real y confirmar el piso, por ejemplo con una etiqueta distinta en cada planta |
| Sin motores | Una persona mueve el prototipo y le acerca las etiquetas | Montarlo sobre una base móvil con navegación |
| Un solo sensor, que solo dice si hay obstáculo o no (2-30 cm) | No ve toda la cabina ni distingue una puerta de una persona | Añadir sensores de distancia o una cámara de profundidad |
| Un obstáculo de menos de 5 s en la salida no cuenta como intento | Alguien que lo tape de forma intermitente puede retenerlo | Limitar también el tiempo total en la salida |
| HTTP sin cifrar con ThingsBoard | El token y las órdenes viajan en claro | Usar HTTPS o MQTT con TLS |
| Consumo no medido | No se puede dimensionar la batería | Medir la corriente con y sin modo ahorro |
| El FC-51 sigue alimentado en modo ahorro | Su LED infrarrojo consume siempre | Cortar su alimentación con un transistor |
| Montaje sobre protoboard | Cables sueltos | Diseñar una placa y una carcasa |

## 10. Coste y dedicación reales

### 10.1. Coste en materiales

| Componente | Cantidad | Origen | Coste unitario real (€) | Importe pagado (€) | Reposición estimada (€) |
| --- | ---: | --- | ---: | ---: | ---: |
| ESP32 DevKit-C | 1 | Inventario SBC | ND | ND | ND |
| Lector RFID-RC522 | 1 | Inventario SBC | ND | ND | ND |
| Etiquetas RFID | 2 | Inventario SBC | ND | ND | ND |
| Sensor FC-51 | 1 | Inventario SBC | ND | ND | ND |
| Pantalla OLED SSD1306 | 1 | Inventario SBC | ND | ND | ND |
| Zumbador KPMB-G2303L | 1 | Inventario SBC | ND | ND | ND |
| Protoboard | 1 | Inventario SBC | ND | ND | ND |
| Cables Dupont | ND | Inventario SBC | ND | ND | ND |
| **Total** | | | | **ND** | **ND** |

ND = no disponible. Todo el material es del inventario de la asignatura.

### 10.2. Horas de trabajo reales (horas-persona)

Cada miembro ha dedicado unas 4 horas semanales durante 5 semanas.

| Semana (2026) | Actividad | Biao | José María | Lu En | Total (h) |
| --- | --- | ---: | ---: | ---: | ---: |
| 9-15 nov | Planteamiento y base del proyecto: WiFi, portal web, OLED, ThingsBoard y OTA | 4 | 4 | 4 | 12 |
| 16-22 nov | Selección de hardware, diseño del circuito y hojas de datos | 4 | 4 | 4 | 12 |
| 23-29 nov | Base modular del firmware, zumbador y sensor FC-51 | 4 | 4 | 4 | 12 |
| 30 nov-6 dic | Lector RC522, máquina de estados, avisos a Telegram y dashboard | 4 | 4 | 4 | 12 |
| 7-13 dic | Ahorro de energía, bloqueos, pruebas y documentación | 4 | 4 | 4 | 12 |
| **Total** | | **20** | **20** | **20** | **60** |

## 11. Versiones de software y librerías

| Software | Versión | Uso |
| --- | --- | --- |
| Visual Studio Code con la extensión ESP-IDF | 1.149.0 (extensión 1.11.2) | IDE |
| [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/) | 6.1 | Framework (incluye FreeRTOS) |
| [abobija/rc522](https://components.espressif.com/components/abobija/rc522) | 4.0.1 | Lector RFID. Se descarga sola al compilar |
| [nopnop2002/esp-idf-ssd1306](https://github.com/nopnop2002/esp-idf-ssd1306) | ND (copia en [`components/ssd1306`](components/ssd1306/)) | Pantalla OLED |
| [ThingsBoard Cloud](https://thingsboard.io/docs/reference/http-api/) | Servicio web | Plataforma IoT |
| [Telegram Bot API](https://core.telegram.org/bots/api) | Servicio web | Avisos |
| Cirkit Designer IDE | ND | Esquema electrónico |

## 12. Puesta en marcha

Hace falta ESP-IDF 6.1, una cuenta de ThingsBoard con un dispositivo creado y el circuito de la [sección 6](#6-diseño-electrónico-y-conexiones).

1. Descarga el proyecto y abre una terminal con ESP-IDF activado:

   ```bash
   git clone https://github.com/garcj299/rumba-ascensor-SBC.git
   cd rumba-ascensor-SBC
   ```

2. Pon tu red WiFi (opcional: sin este paso, se configura desde el portal web):

   ```bash
   cp spiffs_image/wifi.txt.ejemplo spiffs_image/wifi.txt
   ```

   Edita `spiffs_image/wifi.txt` con el nombre y la contraseña.

3. Pon el token de tu dispositivo en *Rumba Ascensor - ThingsBoard + OTA → Access token del dispositivo*:

   ```bash
   idf.py menuconfig
   ```

4. Compila y graba la placa:

   ```bash
   idf.py build
   idf.py -p /dev/ttyUSB0 flash monitor
   ```

5. La OLED enseña la versión y la red. Acerca primero la etiqueta exterior y luego la interior para registrarlas.

El token y `wifi.txt` se quedan en tu ordenador: están en `.gitignore`. El dashboard, la rule chain de Telegram y la publicación de versiones OTA se explican en el [manual técnico](docs/manual-tecnico.md).

**Si algo falla:**

| Síntoma | Qué mirar |
| --- | --- |
| `HTTP 401` en el log | El token o el servidor de ThingsBoard no son correctos |
| La OLED enseña `espXXXX` | No ha podido conectarse: conéctate a ese punto de acceso y abre `http://192.168.4.1` |
| No graba la placa | Mantén pulsado BOOT, pulsa RST y repite |
| La pantalla no enciende | Revisa SDA (GPIO21) y SCL (GPIO22); en modo ahorro es normal que esté apagada |
