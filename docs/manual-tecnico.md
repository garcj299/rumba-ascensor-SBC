# Rumba Ascensor: manual técnico

Detalle del firmware y de la configuración de ThingsBoard. La descripción general
del proyecto está en el [README](../README.md).

Proyecto fin de asignatura de SBC: un robot móvil usa el ascensor sin modificar
su instalación. El planteamiento está en
[`Anteproyecto SBC25_M09.pdf`](../Anteproyecto%20SBC25_M09.pdf).

Proyecto ESP-IDF (target `esp32`, ESP-IDF v6.1). Sobre una base de WiFi
(fichero `wifi.txt` + portal AP), pantalla de estado en la OLED por I2C,
telemetría a ThingsBoard por HTTP, atributo `periodo_s` y actualización del
firmware por OTA, el robot lleva un zumbador, un sensor de obstáculos FC-51 y
un lector RFID, y una **máquina de estados** lo guía por el ascensor (ver
"Misión"). Las órdenes llegan desde el dashboard de ThingsBoard y los avisos
salen por Telegram. Las conexiones de cada componente están en
[`PINES.md`](../PINES.md).

**Siempre despierto:** WiFi siempre encendida, envío de la telemetría cada
`periodo_s` y `periodo_s` aplicado al instante por long polling. El robot tiene
que atender órdenes en cualquier momento, y la OTA necesita el ESP32 despierto
para recibir el RPC y para la comprobación diaria. Por eso el ahorro de
energía no usa deep sleep: la CPU baja de frecuencia sin carga y, tras un
minuto sin órdenes, se apaga lo que no hace falta (ver "Ahorro de energía").

## Decisiones

- **Binarios en el repositorio OTA de ThingsBoard, no en GitHub**: todo va
  por HTTP, sin certificados ni otro servicio más.
- **Flash a 4 MB con dos ranuras OTA.** Según la
  documentación de la asignatura, la placa (ESP-WROOM-32, DevKit-C) tiene
  16 MB; 4 MB basta y no falla aunque la flash real fuera menor
  (comprobable con `python -m esptool --port /dev/ttyUSB0 flash-id`).
- **"Versión más reciente" = distinta de la asignada en ThingsBoard**, no
  "número mayor": el paquete asignado es la versión que debe tener el device,
  y así también se puede volver atrás sin cable.

- **Versión y hora de la OTA en un solo fichero, `firmware.txt`**, que se
  lee al compilar: cada binario lleva dentro su versión y su hora de
  comprobación diaria.

- **RPC por HTTP con long polling** (sin MQTT), en su propia tarea `tb_rpc`.
  Ver "OTA bajo demanda".

- **Telemetría por claves** (`main/telemetry.c`): cada módulo deja sus datos
  con `telemetry_set_int/bool/str()` y `tb_http` los envía todos en un solo
  JSON cada `periodo_s`. Para añadir un dato no se toca ni `tb_http` ni
  `main.c`; `tb_http_send_now()` lo envía sin esperar al periodo.
- **La OLED tiene un solo dueño** (`main/display.c`, con mutex) y las
  pantallas están en `main/ui.c`: varias tareas pueden escribir sin pisarse.

## OTA al arrancar

```
arranque ─► log "OTA: Firmware rumba_ascensor 1.0.0 (ranura ota_0)"
        ─► WiFi en modo cliente
        ─► GET .../attributes?sharedKeys=fw_title,fw_version,fw_size
             {}                      ─► "Sin firmware asignado"     ─┐
             fw_version == la propia ─► "Ya tiene la version..."   ─┤
             fw_version distinta:                                   │
               GET .../firmware?title=<fw_title>&version=<fw_version>
               escribe en la otra ranura (ota_0 <-> ota_1), log cada 10 %
               comprueba: llegaron fw_size bytes, la imagen es válida,
                 es del proyecto rumba_ascensor y su versión es fw_version
               ─► arrancar desde la ranura nueva y reiniciar        │
               (si algo falla: log de error y sigue con la actual) ─┤
                                                                    ▼
                              telemetría, periodo_s, RPC y OTA diaria
```

- **Particiones** (`partitions.csv`): `nvs`, `otadata` (dice desde qué
  ranura arrancar), `phy_init`, `ota_0` y `ota_1` (1,8 MB cada una; el
  binario ocupa ~965 KB) y `storage` (SPIFFS con `wifi.txt`). Ya no hay
  partición `factory`.
- **Versión del firmware:** `version=` en `firmware.txt` (ver "OTA programada"). Se mete en el binario al compilar (`esp_app_get_description()->version`).
  **Hay que cambiarla antes de compilar cada versión que se publique**; si
  no, el ESP32 se niega a instalarla (la versión del binario no coincide con
  la asignada).
- **Atributos que pone ThingsBoard** al asignar un paquete: `fw_title`,
  `fw_version`, `fw_size`, `fw_checksum`, `fw_checksum_algorithm`. La
  comprobación usa los tres primeros. La descarga es
  `GET /api/v1/<token>/firmware?title=…&version=…` (fichero entero; la API
  admite también trozos con `size` y `chunk`).
- La comprobación va en `app_main`, antes de lanzar las tareas.
- El firmware que se está ejecutando no se toca nunca: si la descarga o
  alguna comprobación falla, arranca como siempre y lo vuelve a intentar en
  el siguiente arranque.

### Publicar una versión nueva

1. Cambiar `version=` en `firmware.txt` (p. ej. `1.0.0` → `1.0.1`) y
   `idf.py build`.
2. En ThingsBoard, *Advanced features → OTA updates* → **+**: título
   `rumba_ascensor`, versión `1.0.1` (la misma que `firmware.txt`; sin espacios,
   van en la URL), perfil del device `Rumba-Ascensor`, tipo *Firmware*, subir
   `build/rumba_ascensor.bin`.
3. *Entities → Devices → Rumba-Ascensor* → editar → *Firmware*: elegir ese
   paquete y guardar.
4. Provocar un arranque: pulsar **RST** (en otras placas se llama EN),
   desenchufar y enchufar el USB, o abrir `idf.py monitor` (reinicia la
   placa). Comprueba en cada arranque y se actualiza solo. **BOOT** no:
   solo sirve para entrar en modo grabación.

Comprobar el servidor sin la placa:

```bash
T=<token>
curl "http://eu.thingsboard.cloud/api/v1/$T/attributes?sharedKeys=fw_title,fw_version,fw_size"
curl -o /tmp/fw.bin "http://eu.thingsboard.cloud/api/v1/$T/firmware?title=rumba_ascensor&version=1.0.1"
cmp /tmp/fw.bin build/rumba_ascensor.bin && echo igual
```

Sin paquete asignado, el primero devuelve `{}`.

## OTA programada a diario

`firmware.txt`, en la raíz del proyecto, se lee al compilar:

```
version=1.0.1
hora_ota=03:00
```

- `version=`: la versión del binario (antes iba en `version.txt`). El
  `CMakeLists.txt` de la raíz la pasa a ESP-IDF como `PROJECT_VER`. Como
  mucho 31 caracteres (ESP-IDF recortaría el resto sin avisar).
- `hora_ota=`: hora diaria, de Madrid, `HH:MM`. El `CMakeLists.txt` la pasa
  a `main/ota.c` (solo a ese fichero) como `OTA_HORA` y `OTA_MINUTO`.
- Si alguno de los dos no es válido, la compilación se para con un error
  que lo dice.
- Tras cambiar el fichero basta `idf.py build`: CMake vuelve a leerlo solo.

En el firmware:

1. Al conectar, `time_sync_start()` (`main/time_sync.c`) pone la zona
   horaria de Madrid (`CET-1CEST,M3.5.0,M10.5.0/3`: cambia sola entre
   horario de invierno y de verano) y pide la hora a `pool.ntp.org` por
   **SNTP** (*Simple Network Time Protocol*): el ESP32 no tiene reloj con
   pila y arranca creyendo que es 1970. Se resincroniza sola cada hora. Si
   SNTP no arranca, se reintenta.
2. La tarea `ota_sched` (`ota_schedule_start()` en `main/ota.c`) espera a
   tener hora. Log: `Hora sincronizada: AAAA-MM-DD hh:mm:ss`.
3. Cada 20 s mira el reloj. Cuando llega la `hora_ota` (o ya ha pasado y
   ese día aún no se ha comprobado), lanza la misma comprobación que al
   arrancar (`ota_check_and_update()`), **sin reiniciar**. Si hay versión
   nueva, la instala y reinicia; si no, sigue. Una vez al día:
   - Si falla (sin WiFi, ThingsBoard caído...), se reintenta cada 5 min,
     hasta 3 intentos ese día.
   - La comprobación del arranque cuenta como la del día si se arrancó con
     la `hora_ota` ya pasada: no se repite nada más tener hora.
   - "Ya ha pasado" y no "es justo ese minuto": así no se pierde si el reloj
     se salta el minuto (una resincronización, o una `hora_ota` entre 02:00
     y 02:59 el día del cambio al horario de verano, que salta de 02:00 a
     03:00: ese día se comprueba a las 03:00).

`ota_check_and_update()` usa un mutex: si dos tareas la llaman a la vez (el
arranque, `ota_sched` y el RPC), la segunda espera a
que acabe la primera.

### Probarlo

La versión que lleva la placa decide la hora, así que la prueba necesita
dos versiones nuevas:

1. `firmware.txt`: `version=1.0.2` y `hora_ota=` unos 10-15 minutos después
   de ahora. `idf.py build`, publicar la 1.0.2 en ThingsBoard, asignarla y
   pulsar RST: se actualiza al arrancar. En el log, `Comprobacion
   programada a diario a las HH:MM` y `Hora sincronizada: ...`.
2. Sin tocar la placa: `firmware.txt` a `version=1.0.3` (la misma hora),
   `idf.py build`, publicar la 1.0.3 y asignarla.
3. Esperar a la hora: `Hora programada (HH:MM): compruebo el firmware` →
   descarga → reinicio en la 1.0.3, sin haber pulsado nada.

## OTA bajo demanda con un botón (RPC)

Un **RPC** (*Remote Procedure Call*) es una orden puntual de ThingsBoard al
device. A diferencia de un atributo compartido, no se guarda: si el ESP32 no
está escuchando cuando se pulsa, se pierde (que es lo que se quiere para
"compruébalo ahora").

### En ThingsBoard

1. **Rule chains → Root Rule Chain:** del *Message Type Switch* sale la
   flecha **RPC Request to Device** hacia un nodo **rpc call request** (viene
   así por defecto).
2. Dashboard **Rumba Ascensor** → *Add widget* → bundle **Control widgets** →
   **RPC Button**:
   - *Target device*: `Rumba-Ascensor`.
   - *RPC method*: `checkFirmware`. *RPC method params*: `{}`.
   - *Is one way command*: **no**. Es de dos vías: TB espera respuesta, así
     que el botón avisa si el ESP32 no escuchaba.
   - *RPC request timeout*: `10000`.
   - *Show RPC command execution error*: **sí**.
   - *RPC request persistent*: **no**. Una pulsación no debe lanzar la OTA
     horas después, cuando el ESP32 vuelva a conectarse.
   - *Button label*: `Comprobar firmware`.

### En el firmware (`main/tb_rpc.c`)

1. La tarea `tb_rpc` espera órdenes con long polling:
   `GET /api/v1/<token>/rpc?timeout=20000` → `200
   {"id":0,"method":"checkFirmware","params":{}}` si llega una (formato real,
   comprobado), o **HTTP 408** si no llega ninguna en 20 s y vuelve a
   esperar.
2. Con `checkFirmware`, **primero contesta**, `POST /api/v1/<token>/rpc/<id>`
   `{"result":"comprobando"}`, y **luego** lanza
   `ota_check_and_update()`, la misma comprobación que al arrancar. Contesta
   antes porque, si hay versión nueva, el ESP32 reinicia sin volver, y la
   descarga tarda más que los 10 s del botón. El resultado sale en el log.
3. Un método que no es `checkFirmware`, `buzzer`, `rfidReset`, `iniciar`,
   `irPiso`, `pausa` ni `cancelar`: no contesta (el botón lo
   muestra como error) y lo apunta en el log.
4. Si cae la red o TB contesta otra cosa, espera 5 s y vuelve a escuchar.
5. Con el mutex de `ota_check_and_update()`, una pulsación durante la
   comprobación diaria espera a que acabe. Mientras comprueba no escucha:
   pulsar otra vez entonces da error en el botón.

### Probarlo

1. `firmware.txt` con `version=1.0.4`. `idf.py build`, publicar
   `build/rumba_ascensor.bin` en ThingsBoard como `rumba_ascensor` 1.0.4, asignarla y
   pulsar RST: se instala al arrancar.
2. Pulsar **Comprobar firmware** con la 1.0.4 asignada. El botón no da error
   y en el log sale `Orden 0 de ThingsBoard: checkFirmware` → `Ya tiene la
   version asignada en ThingsBoard (1.0.4)` → `Comprobacion por RPC
   terminada (pila libre minima: N bytes)`.
3. Para ver una actualización por botón: compilar una 1.0.5, publicarla y
   asignarla, y pulsar el botón (sin RST y lejos de la `hora_ota`).

## Zumbador y su prueba por RPC

El zumbador (KEPO KPMB-G2303L, en `PINES.md`) es **activo**: lleva su propio
oscilador y suena a un tono fijo de ~400 Hz mientras su pin está a nivel alto.
Desde el ESP32 no se puede cambiar ni el tono ni el volumen, solo el ritmo.
Por eso cada aviso es un **patrón**: una secuencia de pitidos y silencios.

| Patrón | Cómo suena | Para qué |
| --- | --- | --- |
| `aviso` | 1 pitido corto (150 ms) | Orden recibida |
| `entrada` | 2 cortos (150 ms, 150 de silencio) | Etiqueta leída, entra en la cabina |
| `obstaculo` | 5 rápidos (100 ms, 100 de silencio) | Algo bloquea la salida |
| `error` | 1 largo (1 s) | Algo ha fallado |

- Los tiempos están en la tabla de `main/buzzer_pattern.c`: cambiar cómo suena
  un aviso es cambiar un número. Ningún paso baja de 100 ms porque el
  zumbador tarda 50 ms en responder (datasheet).
- Suenan en su propia tarea (`main/buzzer.c`): `buzzer_play()` vuelve al
  momento, y un patrón nuevo corta al que esté sonando.
- `RUMBA_USE_BUZZER` (menuconfig) lo desactiva para trabajar en silencio, y
  `RUMBA_BUZZER_GPIO` cambia el pin (25 por defecto).

### En ThingsBoard

Un solo **RPC Button** en el dashboard **Rumba Ascensor**, igual que el de
*Comprobar firmware* (ver arriba), cambiando:

- *RPC method*: `buzzer`. *RPC method params*: `{}`.
- *RPC request timeout*: `5000`.
- *Button label*: `Probar zumbador`.

### En el firmware (`main/tb_rpc.c`)

- Con `buzzer` y params `{}` (el botón), **primero contesta**
  `{"result":"demo"}` y luego hace sonar los cuatro patrones seguidos, con
  800 ms de silencio entre uno y otro. La OLED muestra cuál suena
  (`Estado: Prueba zumbador`, `aviso`, `1 de 4`) y al final `Terminada`.
  Contesta antes porque la demo dura unos 6 s; mientras suena no escucha
  otras órdenes (otra pulsación entonces da 504).
- Con params `{"patron":"aviso"}` (o `"aviso"`) suena solo ese patrón y
  contesta `{"result":"aviso"}`. No lo usa el botón; queda para probar uno
  suelto. Con un patrón que no existe no contesta: el botón da error y en el
  log sale `Orden buzzer sin un patron valido`.

### Probarlo

Pulsar **Probar zumbador**: el botón no da error, suenan los cuatro
patrones en orden con su nombre en la OLED, y en el log sale `Orden N de
ThingsBoard: buzzer` → `BUZZER: Patron "aviso"` … `BUZZER: Patron "error"`.

## Sensor de obstáculos (FC-51)

Un solo FC-51 en el frontal del robot: mira si la cabina está ocupada antes de
entrar y si la salida está libre al llegar. Conexiones en `PINES.md`.

- **Su salida es digital:** obstáculo más cerca del umbral, o no. No mide
  distancias. El umbral se ajusta con el potenciómetro (a la derecha, más
  lejos) y depende del objeto: los oscuros y pequeños se detectan más cerca.
- **Polaridad:** según el texto del datasheet, OUT a nivel bajo con obstáculo
  (y LED verde encendido). El ejemplo de Arduino del mismo PDF dice lo
  contrario; si el polímetro da OUT alto con la mano delante, desactivar
  `RUMBA_IR_ACTIVE_LOW`.
- **Antirrebote** (`main/ir_debounce.c`): la tarea `ir_sensor` lee el pin
  cada 20 ms y un cambio solo cuenta si se repite en 3 lecturas seguidas
  (60 ms). Con un objeto justo en el límite, el comparador del módulo puede
  saltar varias veces.
- En cada cambio: línea en el log (`IR: obstaculo` / `IR: libre`) y clave
  `obstaculo` (true/false) en la telemetría, enviada al momento. No pita: los
  pitidos los decide la misión.
- Los demás módulos preguntan con `ir_sensor_blocked()`.

### Probarlo

1. **Sin firmware**, solo VCC y GND: se enciende el LED rojo. Con la mano
   delante, el verde. Ajustar el potenciómetro a la distancia de "cabina
   ocupada".
2. **Polímetro** entre OUT y GND: anotar el nivel con y sin la mano delante.
3. **Con el firmware**, OUT en GPIO27: al arrancar sale `IR: FC-51 en GPIO27
   (obstaculo = nivel bajo)` y el estado inicial. Con la mano delante, `IR:
   obstaculo`; al quitarla, `IR: libre`.
4. En ThingsBoard, *Devices → Rumba-Ascensor → Latest telemetry*: la clave
   `obstaculo` cambia a la vez.

## Lector RFID (RC522) y etiquetas de las puertas

Un lector RC522 (MFRC522, 13,56 MHz) por SPI lee dos etiquetas pegadas en el
ascensor: la de la **puerta exterior** (el robot ha llegado al ascensor) y la
del **interior de la cabina** (el robot ya está dentro). Conexiones en
`PINES.md`. Se usa la librería
[`abobija/rc522`](https://components.espressif.com/components/abobija/rc522)
4.0.1 (Apache-2.0), declarada en `main/idf_component.yml`: se descarga sola
en `managed_components/` al compilar. Compila con ESP-IDF v6.1.

- **Las etiquetas se aprenden solas** (`main/rfid_tags.c`): mientras falte
  alguna, la primera etiqueta distinta que se lea queda guardada como
  `EXTERIOR` y la segunda como `INTERIOR`. Con las dos guardadas, cualquier
  otra es `DESCONOCIDA`.
- **Se guardan en la NVS** (espacio `rfid`, claves `ext` e `int`): siguen ahí
  tras reiniciar o grabar otro firmware. Solo se borran con el RPC
  `rfidReset` (sin botón en el dashboard) o borrando la flash entera
  (`idf.py erase-flash`).
- **Etiquetas guardadas ahora:**

  | Etiqueta | UID |
  | --- | --- |
  | `EXTERIOR` | `A3:84:43:80` |
  | `INTERIOR` | `F3:E0:45:80` |

- En cada lectura (`main/rfid.c`): línea en el log (`RFID: UID A3:84:43:80
  -> EXTERIOR`), las claves `etiqueta` y `uid` en la telemetría, enviadas al
  momento, la etiqueta y su UID en la OLED, y un pitido: `entrada` si la
  acaba de guardar, `aviso` si ya la conocía y `error` si es desconocida.
- El callback de la librería solo copia el UID a una cola; el trabajo
  (NVS, log, pantalla, telemetría) lo hace la tarea `rfid`. Los demás
  módulos preguntan con `rfid_last_tag()`.
- Si el lector no responde al arrancar, sale `RFID: No se pudo arrancar el
  RC522` y se sigue sin él. `RUMBA_USE_RFID` (menuconfig) lo desactiva, y
  `RUMBA_RFID_*_GPIO` cambian los pines.

### Probarlo

1. Al arrancar, el log dice qué etiquetas hay guardadas: `RFID: Etiqueta
   EXTERIOR guardada: A3:84:43:80`, o `sin guardar` si falta.
2. Acercar una etiqueta a menos de 3-5 cm del lector. Una ya guardada: un
   pitido y `Etiqueta leida` en la OLED. Una nueva con algún hueco libre:
   dos pitidos y `Guardada`. Una tercera: pitido largo y `DESCONOCIDA`.
3. En ThingsBoard, *Latest telemetry*: `etiqueta` y `uid` de la última
   lectura.
4. Para volver a aprenderlas: mandar el RPC `rfidReset` (p. ej. desde
   *Device → RPC*, o un RPC Button temporal con método `rfidReset` y params
   `{}`) y acercar primero la exterior y después la interior.

## Misión: la máquina de estados

El robot no tiene motores: los desplazamientos los hace una persona, y las
etiquetas y el FC-51 confirman dónde está. El ascensor no se toca ni existe:
la llamada, la solicitud de destino y la llegada son mensajes de Telegram, y
el piso en el que está el robot lo lleva el propio firmware (ver "Tener en
cuenta"). La lógica está en `main/mission_fsm.c` (sin dependencias del
ESP32, probada en el PC) y `main/mission.c` la mueve cada 50 ms con las
lecturas del FC-51 y del lector.

Al encender, el robot está **`INACTIVO`**: no sabe en qué piso está.
**Iniciar misión** lo deja en `REPOSO` en el bajo (piso 0). Desde ahí, cada
orden **Ir a piso N** hace un viaje completo hasta el piso N y lo deja otra
vez en `REPOSO`, ya en ese piso, listo para el siguiente. El viaje dura
2,5 s (`RUMBA_MISSION_FLOOR_MS`) por cada piso de diferencia, subiendo o
bajando: del 0 al 3, 7,5 s; del 3 al 1, 5 s.

| Estado | Espera | Pasa a |
| --- | --- | --- |
| `INACTIVO` | La orden `iniciar` | `REPOSO` (piso 0) |
| `REPOSO` | La orden `irPiso` con un piso distinto del actual. Otro `iniciar` lo devuelve al piso 0 | `HACIA_ASCENSOR` |
| `HACIA_ASCENSOR` | La etiqueta **EXTERIOR** | `EN_PUERTA` |
| `EN_PUERTA` | FC-51 bloqueado (= puerta cerrada). Entonces **llama al ascensor** | `ESPERANDO_ASCENSOR` |
| `ESPERANDO_ASCENSOR` | FC-51 libre (= la puerta se ha abierto) | `INSPECCION` |
| `INSPECCION` | FC-51 libre 6 s seguidos: cabina vacía. Si ve algo, cabina ocupada (un intento fallido; al tercero, bloqueo) | `ENTRANDO` / `CABINA_OCUPADA` |
| `CABINA_OCUPADA` | 15 s, y vuelve a la puerta a llamar otra vez | `EN_PUERTA` |
| `ENTRANDO` | La etiqueta **INTERIOR**. Entonces manda la **solicitud de destino** | `VIAJANDO` |
| `VIAJANDO` | 2,5 s por piso de viaje simulado; luego el ascensor **avisa de que ha llegado** y el piso actual pasa a ser el destino | `ESPERANDO_APERTURA` |
| `ESPERANDO_APERTURA` | La puerta cerrada (FC-51 bloqueado, al llegar o después) y luego abierta (libre). Un FC-51 libre sin haberla visto cerrada no cuenta | `SALIDA` |
| `SALIDA` | La etiqueta **EXTERIOR** (= fuera, en el piso destino). Si el FC-51 ve algo, hay alguien en la salida | `REPOSO` / `OBSTACULO_SALIDA` |
| `OBSTACULO_SALIDA` | FC-51 libre. Mientras tanto pita `obstaculo` cada 2 s; cada 5 s seguidos con el obstáculo, un intento fallido (al tercero, bloqueo) | `SALIDA` |

- **Pisos:** de 0 (el bajo) a `RUMBA_MISSION_MAX_FLOOR` (9), sin sótanos.
  `irPiso` se rechaza sin `iniciar` antes, con un viaje en curso, fuera de
  rango o al piso en el que ya está.
- **Bloqueos:** ver "Bloqueos: tres intentos y vuelta a la base".
- **Tiempo máximo:** los estados que esperan algo de fuera
  (`HACIA_ASCENSOR`, `EN_PUERTA`, `ESPERANDO_ASCENSOR`, `ENTRANDO`,
  `ESPERANDO_APERTURA`, `SALIDA` y `OBSTACULO_SALIDA`) se abortan a los
  60 s: vuelta a `REPOSO` con pitido `error`.
- **Cancelar o abortar** deja el robot en `REPOSO` con el último piso
  conocido: el de salida si aún no había llegado, el destino si ya había
  llegado (fin de `VIAJANDO`).
- **Opciones** en menuconfig: `RUMBA_MISSION_INSPECT_S` (6),
  `RUMBA_MISSION_RETRY_S` (15), `RUMBA_MISSION_FLOOR_MS` (2500),
  `RUMBA_MISSION_TIMEOUT_S` (60), `RUMBA_MISSION_MAX_FLOOR` (9),
  `RUMBA_MISSION_MAX_TRIES` (3) y `RUMBA_MISSION_BLOCK_S` (5).
- **Pitidos:** `aviso` al iniciar, al empezar un viaje, al pausar, reanudar,
  cancelar y terminar; `error` con la cabina ocupada y al abortar; `entrada`
  al leer la etiqueta interior; `obstaculo` con alguien en la salida.
- **Pausa:** congela el viaje (no mira el FC-51 ni las etiquetas y los
  tiempos se paran) hasta reanudarlo. Cancelar funciona también en pausa.
- Las lecturas de etiquetas que no tocan en ese estado se ignoran.
- **En cada cambio de estado:** aviso a Telegram, claves `estado` y
  `piso_actual` en la telemetría (enviadas al momento), pantalla en la OLED
  (estado y `Piso 0 -> 3` durante el viaje, `Piso 3` en reposo) y línea en
  el log (`MISION: ...`). Además, `piso_destino` al empezar cada viaje y
  `pausada` (true/false).

### Bloqueos: tres intentos y vuelta a la base

Si alguien no deja entrar o salir al robot, sea un obstáculo fijo o alguien
que lo hace a propósito, no se queda atascado para siempre:

- **Al entrar:** cada cabina ocupada (`INSPECCION` ve algo) es un intento
  fallido. Los dos primeros esperan 15 s y vuelven a llamar al ascensor,
  como siempre; el tercero es un **bloqueo**.
- **Al salir:** cada 5 s seguidos (`RUMBA_MISSION_BLOCK_S`) con un obstáculo
  delante son un intento fallido, avisado por Telegram (`SALIDA: obstáculo
  durante 5 s, intento de salida 1 de 3 fallido.`). Un obstáculo más corto no
  cuenta: alguien que pasa por delante no gasta intentos. Los intentos de
  episodios distintos se suman. Con un obstáculo fijo, el bloqueo llega a los
  15 s.
- Los intentos se cuentan por fase: al entrar en la cabina (o al empezar un
  viaje) vuelven a 0.

Con un **bloqueo** (pitido `error` y aviso `BLOQUEO: ...`), el viaje se
aborta y el robot **vuelve a la base, el piso 0**, que pasa a ser el nuevo
destino (`piso_destino` = 0 en el dashboard):

| Dónde | Qué hace |
| --- | --- |
| Al entrar, en un piso distinto del 0 | Desde la puerta (`EN_PUERTA`) vuelve a llamar al ascensor, ahora para ir al 0, con el recorrido de siempre |
| Al salir, en un piso distinto del 0 | Sigue dentro de la cabina, con el 0 como nuevo destino: `ENTRANDO` espera la etiqueta **interior** (confirma que está dentro), luego solicitud de destino al 0, `VIAJANDO` con su tiempo (2,5 s por piso) y salida en el 0, como en un viaje normal |
| Ya en el piso 0, o bloqueado otra vez durante la vuelta | Aborta del todo: `REPOSO` donde esté (en la puerta o dentro de la cabina) |

Después no reintenta solo: el aviso dice que hay que **intentarlo más
tarde**, y el siguiente viaje lo manda una persona desde el dashboard. Al
llegar a la base: `REPOSO: de vuelta en la base (piso 0) tras el bloqueo. El
viaje al piso 3 no se ha completado: inténtalo más tarde.`

Avisos de ejemplo:

```
CABINA_OCUPADA: cabina ocupada (intento 2 de 3), reintentando en 15 s.
BLOQUEO: 3 intentos fallidos al entrar en el ascensor en el piso 2. Viaje al piso 5 abortado; volviendo a la base (piso 0).
BLOQUEO: 3 intentos fallidos al salir de la cabina en el piso 3. Nuevo destino: piso 0 (la base), en el ascensor.
ENTRANDO: nuevo destino, piso 0 (la base). Dentro de la cabina en el piso 3: esperando la etiqueta interior para pedir el piso 0.
Robot → ascensor: solicitud de destino, piso 0.
VIAJANDO: volviendo a la base. Bajando del piso 3 al 0 (3 pisos, 7,5 s)...
BLOQUEO: 3 intentos fallidos al entrar en el ascensor en el piso 2, también en la vuelta a la base. Se queda en la puerta del ascensor en el piso 2: inténtalo más tarde.
```

Un obstáculo intermitente de menos de 5 s cada vez no cuenta como intento:
el robot sigue esperando a que se despeje (decisión de diseño, para no
abortar por gente que pasa).

### Avisos a Telegram

Cada aviso sale **una sola vez** como telemetría suelta, `{"mensaje":"..."}`
(`main/notify.c`, con su cola y su tarea), y una rule chain de ThingsBoard lo
reenvía a Telegram. No va en la tabla de telemetría porque esa se envía
entera cada `periodo_s` y el aviso saldría repetido. Quedan además guardados
como serie temporal: el último se ve en la tarjeta del dashboard.

Un aviso por estado, más uno por cada comunicación con el ascensor. Iniciar
y un viaje del 0 al 3:

```
REPOSO: robot iniciado en el piso 0 (bajo). Esperando a que le digan a qué piso ir.
HACIA_ASCENSOR: viaje del piso 0 al 3. Yendo al ascensor.
EN_PUERTA: en la puerta del ascensor (etiqueta exterior). Esperando a que la puerta esté cerrada para llamarlo.
Robot → ascensor: petición de ascensor en el piso 0, el robot espera en la puerta.
ESPERANDO_ASCENSOR: ascensor llamado, esperando a que abra la puerta.
INSPECCION: puerta abierta, comprobando que la cabina esté libre (6 s).
CABINA_OCUPADA: cabina ocupada, reintentando en 15 s.
ENTRANDO: cabina libre, entrando en el ascensor.
Robot → ascensor: solicitud de destino, piso 3.
VIAJANDO: dentro de la cabina (etiqueta interior). Subiendo del piso 0 al 3 (3 pisos, 7,5 s)...
Ascensor → robot: he llegado al piso 3, abriendo puertas.
ESPERANDO_APERTURA: en el piso 3, esperando a que se abra la puerta de la cabina.
SALIDA: puerta abierta, saliendo de la cabina en el piso 3.
OBSTACULO_SALIDA: hay alguien en la salida, esperando a que se aparte.
SALIDA: salida despejada, saliendo de la cabina.
REPOSO: viaje completado, el robot está en el piso 3.
```

Y también `REPOSO: posición reiniciada, el robot está en el piso 0 (bajo).`,
`REPOSO: viaje cancelado desde el dashboard en VIAJANDO. Piso actual: 0.`,
`REPOSO: viaje abortado, 60 s sin avanzar en ESPERANDO_APERTURA. Piso
actual: 3.`, `Viaje pausado en VIAJANDO.` y `Viaje reanudado en VIAJANDO.`

### En ThingsBoard

1. **Rule chain `Telegram Mision`** (nueva, como `Telegram Alarmas`):
   *Input* → **script** de filtro `Tiene mensaje` (`return msg.mensaje !=
   null;`) → por **True** → **script** de transformación `Mensaje mision`
   (`{chat_id, text: msg.mensaje}`, el chat id de `Mensaje Telegram`) →
   *REST API call* `Enviar Telegram` (la misma URL con el token, POST,
   `Content-Type: application/json`). En el *Root Rule Chain*, del *Message
   Type Switch* sale una relación **Post telemetry** más (la que ya hay va a
   *Save Timeseries*) hacia un nodo *rule chain* → `Telegram Mision`. La
   telemetría periódica también pasa por ahí, pero el filtro la para.
   Probarlo sin placa: `curl -X POST
   http://eu.thingsboard.cloud/api/v1/<token>/telemetry -H "Content-Type:
   application/json" -d '{"mensaje":"prueba"}'` tiene que llegar a
   Telegram.
2. **Una sola tarjeta** en el dashboard **Rumba Ascensor**: una
   *Markdown/HTML Card* con el device como origen de datos y las claves
   `estado`, `piso_actual`, `piso_destino`, `pausada`, `ahorro` y `mensaje`. Texto
   (`<br>` para los saltos de línea):

   ```markdown
   ### Rumba Ascensor
   **Estado:** ${estado}<br>
   **Piso actual:** ${piso_actual:0}<br>
   **Piso destino:** ${piso_destino:0}<br>
   **Pausado:** ${pausada}<br>
   **Modo ahorro:** ${ahorro}<br>
   **Último aviso:** ${mensaje}
   ```

   El título propio del widget se quita (pestaña *Widget card*): el texto ya
   lleva uno, y con los dos se pisan con los botones.
3. **Órdenes:** botones en la barra del título de la tarjeta. En el editor
   del widget, modo **Advanced** → pestaña **Actions** → **+**, con *Action
   source* `Widget header button` y *Type* `Custom action`:

   | Botón | Icono | `method` | `params` |
   | --- | --- | --- | --- |
   | Iniciar misión | `power_settings_new` | `iniciar` | `{}` |
   | Ir a piso | `swap_vert` | `irPiso` | `{ piso: N }`, preguntado al pulsar |
   | Pausar / Reanudar | `pause` | `pausa` | `{}` |
   | Cancelar viaje | `stop` | `cancelar` | `{}` |
   | Modo ahorro | `battery_saver` | `ahorro` | `{}` |

   Código de **Ir a piso** (va dentro de la función que ya trae el editor):

   ```js
   const respuesta = prompt('¿A qué piso? (0-9)');
   if (respuesta === null || respuesta.trim() === '') {
     return;
   }
   const id = entityId ? entityId.id : 'PEGA_AQUI_EL_ID_DEL_DEVICE';
   widgetContext.http.post('/api/plugins/rpc/twoway/' + id, {
     method: 'irPiso',
     params: { piso: parseInt(respuesta, 10) },
     timeout: 5000
   }).subscribe(
     r => widgetContext.showSuccessToast('ESP32: ' + (r && r.result ? r.result : JSON.stringify(r)), 3000),
     e => widgetContext.showErrorToast('Sin respuesta del ESP32 (' + e.status + ')')
   );
   ```

   Los otros cuatro, igual pero sin las cuatro primeras líneas, con su
   `method` y `params: {}`. `entityId` es el device de la tarjeta; si no
   llega (aviso con 400 o 404), se pega el ID del device (*Dispositivos* →
   el device → *Copiar ID del dispositivo*). El aviso enseña lo que contesta
   el ESP32: `iniciado en el piso 0`, `viaje al piso N iniciado`,
   `rechazada: primero Iniciar mision`, `rechazada: hay un viaje en curso`,
   `rechazada: el piso va de 0 a 9`, `rechazada: ya esta en el piso N`,
   `falta el piso...`, `pausado`, `reanudado`, `cancelado` o `no hay viaje en
   curso`. Un 408 es que el ESP32 no ha contestado a tiempo.
4. Tras un reinicio, `estado` vuelve a `INACTIVO`, pero `piso_actual` y
   `piso_destino` siguen enseñando el último valor que recibió ThingsBoard
   hasta el siguiente **Iniciar misión**.

### Probarlo

Con las dos etiquetas guardadas y la mano (o una cartulina) como "puerta"
delante del FC-51:

1. **Ir a piso** antes de nada → `rechazada: primero Iniciar mision`.
   **Iniciar misión** → `REPOSO: robot iniciado en el piso 0` y un pitido.
2. **Ir a piso** → `3` → `HACIA_ASCENSOR` y un pitido. Con `0`, `rechazada:
   ya esta en el piso 0`; con `12`, `rechazada: el piso va de 0 a 9`.
3. Acercar la etiqueta **exterior** → `EN_PUERTA`. Con la mano delante del
   FC-51 (puerta cerrada): petición de ascensor y `ESPERANDO_ASCENSOR`.
4. Quitar la mano (se abre la puerta) → `INSPECCION`. Para probar la cabina
   ocupada, poner la mano antes de 6 s: `CABINA_OCUPADA`, pitido largo y, a
   los 15 s, vuelta a `EN_PUERTA`. Si no, a los 6 s, `ENTRANDO`.
5. Acercar la etiqueta **interior** → solicitud de destino, `VIAJANDO` y dos
   pitidos. Poner la mano delante (la puerta de la cabina, cerrada durante el
   viaje). A los 7,5 s: "he llegado al piso 3", `ESPERANDO_APERTURA` y
   `piso_actual` = 3.
6. Quitar la mano (se abre la puerta) → `SALIDA`. Si al llegar no había mano,
   no sale: hay que taparlo y destaparlo.
7. Mano delante → `OBSTACULO_SALIDA`, pitidos rápidos cada 2 s; quitarla →
   `SALIDA`. Acercar la **exterior** → `REPOSO: viaje completado, el robot
   está en el piso 3`.
8. **Ir a piso** → `1`: el mismo recorrido, ahora `Bajando del piso 3 al 1
   (2 pisos, 5 s)`.
9. Sin hacer nada en un estado que espera, a los 60 s: `REPOSO: viaje
   abortado...` y pitido largo.
10. **Bloqueo al salir:** viaje del 0 al 3 y, en `SALIDA`, mano fija delante
    del FC-51. A los 5 y 10 s, avisos de intento fallido; a los 15 s,
    `BLOQUEO` y `ENTRANDO` con el 0 como destino (`piso_destino` = 0 en el
    dashboard). No viaja hasta acercar la etiqueta **interior**: entonces,
    solicitud de destino al 0 y `VIAJANDO: volviendo a la base` (del 5, 12,5
    s). Al llegar, tapar y destapar (puerta) y acercar la **exterior** →
    `REPOSO: de vuelta en la base`.
11. **Bloqueo al entrar en el 0:** en `INSPECCION`, poner la mano tres veces
    (tras cada `CABINA_OCUPADA`, tapar y destapar para la puerta): al
    tercero, `BLOQUEO ... en el piso 0 (la base)` y `REPOSO` en el 0.

### Tener en cuenta en un proyecto real

- **La comunicación con el ascensor no se simula.** Aquí la llamada, la
  solicitud de destino y la llegada son solo avisos de Telegram, el viaje
  dura un tiempo fijo por piso y el piso en el que está el robot lo lleva el
  propio firmware: empieza en el bajo con **Iniciar misión** y pasa a ser el
  destino al llegar. En un proyecto real habría que mandar de verdad las
  órdenes al ascensor y que el robot supiera en qué piso está realmente, en
  lugar de suponerlo.

## Ahorro de energía

Sin deep sleep: el robot tiene que atender órdenes en cualquier momento, así
que la WiFi no se apaga nunca y el ESP32 nunca deja de correr. El ahorro va
en dos niveles (`main/power.c`).

**Siempre:**

- **DFS** (escalado dinámico de frecuencia, `CONFIG_PM_ENABLE`): la CPU va a
  160 MHz cuando hay trabajo y baja sola a 80 MHz cuando no lo hay. 80 MHz es
  el mínimo elegido porque así el bus APB no cambia (en el ESP32 vale 80 MHz
  desde 80 MHz de CPU hacia arriba) y UART, I2C y SPI siguen igual. Sin light
  sleep.
- **Modem sleep** de la WiFi (`WIFI_PS_MIN_MODEM`): la radio duerme entre
  balizas del punto de acceso. Sigue conectada; las respuestas pueden tardar
  unas decenas de ms más.

**Modo ahorro**, tras **1 minuto sin órdenes** (`RUMBA_POWER_IDLE_S`, 60) con
el robot en `INACTIVO` o `REPOSO`. Cuenta desde la última orden del dashboard
o el último cambio de estado; con un viaje en curso (también en pausa) nunca
entra. Solo con la WiFi conectada en modo cliente: en modo AP la OLED tiene
que seguir enseñando cómo configurarla.

| Qué | En modo ahorro | Al salir |
| --- | --- | --- |
| OLED | Apagada (`ssd1306_display_off`: el SSD1306 en reposo) | Encendida, con la pantalla de la misión |
| Lector RC522 | Parado y en *hard power-down*: pin RST a 0 (5 µA máximo según el datasheet, sin campo de RF) | Arranca de cero (reset por RST e inicialización) |
| FC-51 | La tarea deja de leerlo | Lectura nueva al momento |
| Telemetría | Cada `RUMBA_POWER_TB_PERIOD_S` (60 s) si `periodo_s` es menor; `periodo_actual` dice el que se usa | Vuelve a `periodo_s` |

- Al entrar: aviso a Telegram (`AHORRO: 1 min sin órdenes en REPOSO. Pantalla,
  lector RFID y sensor de obstáculos apagados; telemetría cada 60 s. Cualquier
  orden del dashboard lo despierta.`) y la clave `ahorro` a `true`.
- **Cualquier orden** del dashboard lo quita antes de atenderla (`AHORRO
  desactivado: orden del dashboard.`, un pitido `aviso` y `ahorro` a `false`).
  La WiFi y el long polling siguen activos, así que la orden llega igual. Con
  **Ir a piso**, el lector tarda unos 200 ms en volver: de sobra antes de
  llegar a la puerta.
- **RPC `ahorro`** (`{}`): lo activa a mano o lo quita. Con un viaje en curso
  contesta `rechazada: hay un viaje en curso`; si no, `modo ahorro activado`
  o `modo ahorro desactivado`.
- `RUMBA_POWER_SAVE` (menuconfig) quita el modo ahorro; el DFS y el modem
  sleep siguen.

### Probarlo

1. Al arrancar, en el log: `POWER: DFS: CPU entre 80 y 160 MHz` y, al
   conectar, `POWER: WiFi en modem sleep`.
2. **Iniciar misión** y esperar 1 minuto sin tocar nada: se apaga la OLED, el
   log dice `RC522 apagado (hard power-down, RST=GPIO4 a 0)` y `Lectura del
   FC-51 parada`, llega el aviso a Telegram y la tarjeta enseña `Modo ahorro:
   true`. Una etiqueta acercada al lector no hace nada.
3. **Ir a piso** → `2`: un pitido, la OLED vuelve, `RC522 encendido otra vez`
   y empieza el viaje como siempre.
4. El botón **Modo ahorro** lo activa al momento; otra pulsación lo quita.
   Durante un viaje, `rechazada: hay un viaje en curso`.
5. Con un polímetro en serie con la alimentación se puede medir la
   diferencia (no medido aún).

### Tener en cuenta

- El FC-51 sigue alimentado en modo ahorro (su LED infrarrojo consume
  siempre): apagarlo del todo necesitaría un transistor que corte su VCC
  desde un GPIO.
- Light sleep automático ahorraría más, pero el ESP32 se dormiría entre
  ticks: se ha dejado fuera para no complicar el zumbador, el SPI del lector
  y el long polling.

## Verificación de la actualización

El ESP32 informa a ThingsBoard por **telemetría**, con las claves que usa
la OTA de ThingsBoard (las mismas que lee su dashboard *Firmware*). En
ThingsBoard no hay que configurar nada para recibirlas.

- **Al arrancar** (`ota_report_boot()` en `main/ota.c`, tras conectar y
  antes de la comprobación del arranque): `current_fw_title` y `current_fw_version`, sacados de la propia
  imagen.
- **Durante una actualización** (`ota_check_and_update()`), solo si hay
  una versión distinta que instalar, `fw_state`:

  | Momento | `fw_state` |
  | --- | --- |
  | Antes de descargar | `DOWNLOADING` |
  | Llegan exactamente `fw_size` bytes | `DOWNLOADED` |
  | Imagen válida (`esp_ota_end`), mismo proyecto y versión = la asignada | `VERIFIED` |
  | Justo antes de reiniciar | `UPDATING` |
  | Cualquier fallo | `FAILED`, con el motivo en `fw_error` |

  `QUEUED` e `INITIATED` los pone ThingsBoard al asignar el paquete.
- **El resultado, tras reiniciar:** antes de reiniciar se guarda en NVS
  (espacio `ota`, clave `pendiente`) la versión instalada. Al arrancar,
  `ota_report_boot()` la compara con la que ha arrancado: si coinciden,
  `UPDATED`; si no, `FAILED` con `fw_error` = "arranco la X en vez de la
  Y". La marca se borra solo cuando ThingsBoard ha recibido el resultado:
  sin red, se informa en el siguiente arranque.

Sin cambios si ya tiene la versión asignada, si no hay paquete o si
ThingsBoard no contesta (en ese caso tampoco se podría informar).

### Probarlo

1. Con la placa en la 1.0.5: `firmware.txt` a `version=1.0.6`,
   compilar, publicar la 1.0.6 y asignarla.
2. Pulsar **Comprobar firmware**. En el device → *Latest telemetry*:
   `fw_state` pasa por `DOWNLOADING`, `DOWNLOADED`, `VERIFIED` y
   `UPDATING`; tras reiniciar, `UPDATED` y `current_fw_version` = `1.0.6`.
   En el log: `Actualizacion a 1.0.6 completada`.

## ThingsBoard: `periodo_s` y Telegram

- En el device, *Attributes → Shared attributes*: `periodo_s` (entero, 1-60).
  El ESP32 lo lee al arrancar y luego hace *long polling* HTTP (hasta 20 s; sin
  cambios, **HTTP 408**). El periodo nuevo se aplica en el acto y se confirma con
  `periodo_actual` en la telemetría.
- Rule chain `Telegram Alarmas`: script TBEL que arma `{chat_id, text}` →
  *REST API call* `POST https://api.telegram.org/bot<token>/sendMessage`.
  Se llama desde el *Message Type Switch* del Root Rule Chain con
  **Alarm Created** y **Alarm Cleared**. Telegram exige `https://` (con
  `http://` da 301 y el nodo falla). Ahora mismo ninguna regla de alarma la
  dispara. Los avisos de la misión usan su mismo nodo de Telegram (ver
  "Avisos a Telegram").
- En `idf.py menuconfig` el menú es *Rumba Ascensor - ThingsBoard + OTA*, con las
  opciones `RUMBA_USE_OLED`, `RUMBA_USE_BUZZER`, `RUMBA_BUZZER_GPIO`,
  `RUMBA_USE_IR`, `RUMBA_IR_GPIO`, `RUMBA_IR_ACTIVE_LOW`, `RUMBA_USE_RFID`,
  los pines del lector (`RUMBA_RFID_SCK_GPIO`, `_MISO_`, `_MOSI_`, `_CS_` y
  `_RST_`), las opciones de la misión (`RUMBA_MISSION_INSPECT_S`,
  `_RETRY_S`, `_FLOOR_MS`, `_TIMEOUT_S` y `_MAX_FLOOR`) y las del modo ahorro
  (`RUMBA_POWER_SAVE`, `RUMBA_POWER_IDLE_S` y `RUMBA_POWER_TB_PERIOD_S`).

## Conexionado

Las conexiones de cada componente al ESP32 están en [`PINES.md`](../PINES.md), y el
plan del montaje en [`plan-circuito.pdf`](plan-circuito.pdf). La OLED
está activada por defecto (`RUMBA_USE_OLED`); si al arrancar no contesta por
I2C, sale el aviso `DISPLAY: La OLED no contesta en 0x3c` y se sigue sin ella.

### Estructura

| Fichero | Qué hace |
| --- | --- |
| `main/main.c` | Orquesta el arranque: NVS, pantalla, SPIFFS, intento STA (y tareas en línea) o paso a AP |
| `main/cred_store.c` | Lee/escribe `/spiffs/wifi.txt` |
| `main/wifi_manager.c` | Driver WiFi: conexión STA con espera por eventos, AP `espXXXX`, escaneo |
| `main/web_portal.c` | Servidor HTTP: `GET /` (escaneo + formulario), `POST /connect` (guardar + reiniciar) |
| `main/display.c` | Único dueño de la OLED SSD1306: 8 filas de 16 caracteres, con mutex |
| `main/ui.c` | Pantallas de estado (conectando, conectado, modo AP y una genérica de estado) sobre `display.c` |
| `main/buzzer.c` | Zumbador: tarea que reproduce los patrones; `buzzer_play()` no bloquea |
| `main/buzzer_pattern.c` | Tabla de patrones del zumbador (pitidos y silencios en ms) y sus nombres |
| `main/ir_sensor.c` | Sensor de obstáculos FC-51: tarea que lo lee cada 20 ms; cada cambio va al log y a la telemetría (`obstaculo`) |
| `main/ir_debounce.c` | Antirrebote: un cambio cuenta tras 3 lecturas iguales seguidas |
| `main/rfid.c` | Lector RC522 (librería `abobija/rc522`): tarea que recibe cada UID leído, lo identifica, guarda las etiquetas nuevas en la NVS y lo manda al log, la OLED y la telemetría (`etiqueta`, `uid`) |
| `main/rfid_tags.c` | Las dos etiquetas (EXTERIOR, INTERIOR): las aprende, reconoce un UID y lo pasa a texto |
| `main/idf_component.yml` | Componentes del registro de Espressif (`abobija/rc522`) |
| `main/mission.c` | Tarea de la misión: cada 50 ms pasa el FC-51 y las etiquetas a la máquina de estados y hace lo que diga (avisos, telemetría `estado` y `piso_actual`, OLED, pitidos); órdenes `iniciar`, `irPiso`, `pausa` y `cancelar` |
| `main/mission_fsm.c` | Máquina de estados de la misión y textos de sus avisos, sin dependencias del ESP32 |
| `main/power.c` | Ahorro de energía: DFS, modem sleep de la WiFi y modo ahorro (apaga OLED y RC522, para el FC-51 y alarga el periodo de la telemetría) |
| `main/notify.c` | Avisos a Telegram: cola y tarea que los envía uno a uno como `{"mensaje":"..."}` |
| `main/telemetry.c` | Tabla clave-valor de la telemetría y su JSON; la rellena cada módulo |
| `main/tb_http.c` | Tarea que envía toda la telemetría y el periodo en uso a ThingsBoard por HTTP cada `periodo_s`, o al momento con `tb_http_send_now()` |
| `main/tb_attr.c` | Tarea que lee el atributo compartido `periodo_s` y escucha sus cambios (long polling); lectura de atributos compartidos para la OTA |
| `main/ota.c` | OTA: lee `fw_*`, descarga el firmware de ThingsBoard, lo instala en la otra ranura y reinicia; comprobación diaria a la `hora_ota`; informa a ThingsBoard de la versión y del estado de la actualización |
| `main/time_sync.c` | Zona horaria de Madrid y hora por SNTP (`pool.ntp.org`) |
| `main/tb_rpc.c` | Tarea que espera órdenes RPC (long polling): `checkFirmware` lanza la comprobación OTA, `buzzer` hace sonar un patrón, `rfidReset` olvida las etiquetas, `iniciar`, `irPiso`, `pausa` y `cancelar` mandan en la misión y `ahorro` activa o quita el modo ahorro; cualquier otra orden lo quita |
| `main/Kconfig.projbuild` | Opciones de `menuconfig` (servidor, token, periodo inicial, OLED, zumbador, sensor de obstáculos, lector RFID, tiempos y pisos de la misión, modo ahorro) |
| `components/ssd1306` | Librería `nopnop2002/esp-idf-ssd1306` |
| `partitions.csv` | Tabla de particiones OTA: `otadata`, `ota_0`, `ota_1` (1,8 MB) y SPIFFS `storage` (256 KB) |
| `firmware.txt` | Versión del firmware (la que se compara con `fw_version`) y hora diaria de la comprobación OTA; se lee al compilar |
| `spiffs_image/wifi.txt` | Contenido inicial del fichero de configuración. No se sube al repositorio: se crea copiando `wifi.txt.ejemplo` |
| `sdkconfig` | Configuración completa, con el token de ThingsBoard. No se sube al repositorio: lo genera ESP-IDF y el token se pone en `idf.py menuconfig` |
| `sdkconfig.defaults` | Flash 4 MB, tabla de particiones propia, pila de `main` a 6 KB, cabeceras HTTP de hasta 1 KB, OLED I2C en GPIO21/22, gestión de energía (DFS) |

## Compilar y flashear

```bash
source <carpeta de esp-idf>/export.sh
cd <carpeta del proyecto>
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

> **Primera vez en la placa, por cable:** el firmware anterior rechaza por OTA
> los binarios de otro proyecto, así que `rumba_ascensor` no le llegaría desde
> ThingsBoard: `idf.py -p /dev/ttyUSB0 flash monitor`. `wifi.txt` vuelve al de
> `spiffs_image/`. Desde ahí, las versiones nuevas llegan por ThingsBoard;
> `idf.py flash` por cable siempre deja el firmware en `ota_0`.

### Probarlo

Con el hotspot activo, el log muestra `Modo CLIENTE (STA) conectado a
"<red de wifi.txt>"`, `TB_ATTR: Valor en ThingsBoard:
{"shared":{"periodo_s":5}}` y `TB_HTTP: Enviado {"periodo_actual":5}` cada 5 s.
En ThingsBoard, *Devices → Rumba-Ascensor → Latest telemetry*, aparece
`periodo_actual`; al cambiar `periodo_s` se actualiza al momento (en el log,
`TB_HTTP: Periodo cambiado a N s`).

En la OLED: `Conectando a` y la red al arrancar; después la versión y la red.
Sin red (hotspot apagado), `Sin WiFi. Red:` con el punto de acceso `espXXXX` y
`192.168.4.1`.

Si `idf.py flash` no conecta: mantener BOOT, pulsar RST y repetir.

Sin ESP32 se puede comprobar el servidor desde el PC:

```bash
curl -X POST http://eu.thingsboard.cloud/api/v1/<token>/telemetry \
  -H "Content-Type: application/json" -d '{"periodo_actual": 5}'
```

`HTTP 401` en el log → token o servidor incorrectos.

## Enlaces

- ThingsBoard, HTTP Device API: https://thingsboard.io/docs/reference/http-api/
- ThingsBoard, atributos por HTTP (long polling): https://thingsboard.io/docs/reference/http-api/attributes/
- ThingsBoard, MQTT Device API: https://thingsboard.io/docs/reference/mqtt-api/
- Telegram, tutorial de bots: https://core.telegram.org/bots/tutorial
- Llamada a la API de Telegram para un canal: https://help.nethunt.com/en/articles/6253243-how-to-make-an-api-call-to-the-telegram-channel
- ESP-IDF `esp_http_client`: https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_http_client.html
