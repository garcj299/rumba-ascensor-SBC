# Rumba Ascensor - Coordinación segura entre robots y ascensores (ESP32 + ThingsBoard)

Proyecto fin de asignatura de SBC: un robot móvil usa el ascensor sin modificar
su instalación. El planteamiento está en
[`Anteproyecto SBC25_M09.pdf`](Anteproyecto%20SBC25_M09.pdf).

Proyecto ESP-IDF (target `esp32`, ESP-IDF v6.1). Esta es la base sobre la que se
añade el resto: WiFi (fichero `wifi.txt` + portal AP), LDR enviada a ThingsBoard
por HTTP (`luz`, 0-100) y mostrada en el OLED por I2C, atributo `periodo_s` y
actualización del firmware por OTA.

**Modo continuo, sin deep sleep** (`RUMBA_DEEP_SLEEP = n` por defecto): WiFi
siempre encendida, LDR cada 500 ms, envío cada `periodo_s` y `periodo_s` aplicado
al instante por long polling. La OTA necesita el ESP32 despierto para recibir el
RPC y para la comprobación diaria.

## Decisiones

- **Binarios en el repositorio OTA de ThingsBoard, no en GitHub**: todo va
  por HTTP, sin certificados ni otro servicio más.
- **Flash a 4 MB con dos ranuras OTA.** Según
  `../SBC_ESP32-DescGen_vOct24.pdf`, la placa (ESP-WROOM-32, DevKit-C) tiene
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
                                         LDR + envío + periodo_s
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
- La comprobación va en `app_main`, antes de lanzar las tareas. Con la
  opción de deep sleep activada, solo al encender o pulsar RST (no en cada
  despertar).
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

En el firmware, solo en modo continuo:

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

Solo en modo continuo: con deep sleep el ESP32 estaría dormido a esa hora.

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

### En el firmware (`main/tb_rpc.c`, solo en modo continuo)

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
3. Otro método: no contesta (el botón lo muestra como error) y lo apunta en
   el log.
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

## Verificación de la actualización

El ESP32 informa a ThingsBoard por **telemetría**, con las claves que usa
la OTA de ThingsBoard (las mismas que lee su dashboard *Firmware*). En
ThingsBoard no hay que configurar nada para recibirlas.

- **Al arrancar** (`ota_report_boot()` en `main/ota.c`, tras conectar y
  antes de la comprobación del arranque; con deep sleep, solo en arranque
  en frío): `current_fw_title` y `current_fw_version`, sacados de la propia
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

## ThingsBoard: alarmas, Telegram y `periodo_s`

- *Alarms → Alarm rules*, aplicadas al device `Rumba-Ascensor`:
  - `Luz baja` (simple, Warning): `luz` < 20; se borra con `luz` ≥ 20.
  - `Oscuridad sostenida` (compleja, Critical): `luz_media20` < 30 **y**
    `luz` < 30; se borra con `luz_media20` ≥ 30.
- Rule chain `Telegram Alarmas`: script TBEL que arma `{chat_id, text}` →
  *REST API call* `POST https://api.telegram.org/bot<token>/sendMessage`.
  Se llama desde el *Message Type Switch* del Root Rule Chain con
  **Alarm Created** y **Alarm Cleared**. Telegram exige `https://` (con
  `http://` da 301 y el nodo falla).
- En el device, *Attributes → Shared attributes*: `periodo_s` (entero, 1-60).
  El ESP32 lo lee al arrancar y luego hace *long polling* HTTP (hasta 20 s; sin
  cambios, **HTTP 408**). El periodo nuevo se aplica en el acto y se confirma con
  `periodo_actual` en la telemetría.
- `luz_media20` es la media de los 20 últimos envíos.
- En `idf.py menuconfig` el menú es *Rumba Ascensor - ThingsBoard + OTA*, con las
  opciones `RUMBA_DEEP_SLEEP` y `RUMBA_USE_OLED`.

## Conexionado

El OLED hay que conectarlo: está activado por defecto (`RUMBA_USE_OLED`).

| Componente | Pin del módulo | GPIO del ESP32 |
| --- | --- | --- |
| OLED SSD1306 (I2C, 128x64) | VCC | 3V3 |
| | GND | GND |
| | SDA | GPIO21 |
| | SCL | GPIO22 |
| LDR (divisor de tensión) | extremo 1 de la LDR | 3V3 |
| | punto medio LDR–resistencia | GPIO34 (ADC1_CH6) |
| | extremo de la resistencia (~10 kΩ) | GND |

Más luz → más tensión en GPIO34 → valor bruto más alto (0-4095). A
ThingsBoard se envía normalizado: `luz` = 0-100 (`ldr_monitor_get_percent()`).

### Estructura

| Fichero | Qué hace |
| --- | --- |
| `main/main.c` | Orquesta el arranque: NVS, SPIFFS, intento STA o paso a AP; ciclo de deep sleep (si se activa) |
| `main/cred_store.c` | Lee/escribe `/spiffs/wifi.txt` |
| `main/wifi_manager.c` | Driver WiFi: conexión STA con espera por eventos, AP `espXXXX`, escaneo |
| `main/web_portal.c` | Servidor HTTP: `GET /` (escaneo + formulario), `POST /connect` (guardar + reiniciar) |
| `main/ldr_monitor.c` | Tarea que lee la LDR cada 500 ms (modo continuo) o una medida suelta (deep sleep) |
| `main/tb_http.c` | Tarea que envía la última lectura (y el periodo en uso) a ThingsBoard por HTTP |
| `main/tb_attr.c` | Tarea que lee el atributo compartido `periodo_s` y escucha sus cambios (long polling); lectura de atributos compartidos para la OTA |
| `main/ota.c` | OTA: lee `fw_*`, descarga el firmware de ThingsBoard, lo instala en la otra ranura y reinicia; comprobación diaria a la `hora_ota`; informa a ThingsBoard de la versión y del estado de la actualización |
| `main/time_sync.c` | Zona horaria de Madrid y hora por SNTP (`pool.ntp.org`) |
| `main/tb_rpc.c` | Tarea que espera órdenes RPC (long polling) y, con `checkFirmware`, lanza la comprobación OTA |
| `main/Kconfig.projbuild` | Opciones de `menuconfig` (servidor, token, periodo inicial, deep sleep, OLED) |
| `components/ssd1306` | Librería `nopnop2002/esp-idf-ssd1306` |
| `partitions.csv` | Tabla de particiones OTA: `otadata`, `ota_0`, `ota_1` (1,8 MB) y SPIFFS `storage` (256 KB) |
| `firmware.txt` | Versión del firmware (la que se compara con `fw_version`) y hora diaria de la comprobación OTA; se lee al compilar |
| `spiffs_image/wifi.txt` | Contenido inicial del fichero de configuración |
| `sdkconfig.defaults` | Flash 4 MB, tabla de particiones propia, pila de `main` a 6 KB, cabeceras HTTP de hasta 1 KB, OLED I2C en GPIO21/22 |

## Compilar y flashear

```bash
source /home/parzival/esp/v6.1/esp-idf/export.sh
cd /home/parzival/SBC/rumba-ascensor
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

> **Primera vez en la placa, por cable:** el firmware anterior rechaza por OTA
> los binarios de otro proyecto, así que `rumba_ascensor` no le llegaría desde
> ThingsBoard: `idf.py -p /dev/ttyUSB0 flash monitor`. `wifi.txt` vuelve al de
> `spiffs_image/`. Desde ahí, las versiones nuevas llegan por ThingsBoard;
> `idf.py flash` por cable siempre deja el firmware en `ota_0`.

### Probarlo

En modo continuo, con el hotspot activo, el log muestra `Modo CLIENTE (STA) conectado a
<red de wifi.txt>"`, líneas `LDR raw=...` cada 500 ms, `TB_ATTR: Valor en
ThingsBoard: {"shared":{"periodo_s":5}}` y `TB_HTTP: Enviado
{"luz":N,"periodo_actual":5}` cada 5 s. En ThingsBoard, *Devices →
Rumba-Ascensor → Latest telemetry*, el valor de `luz` cambia al tapar/iluminar
la LDR.

Con deep sleep, cada ciclo empieza con un reinicio en el monitor
(`rst:0x5 (DEEPSLEEP_RESET)`) y acaba con `RUMBA: Despierto X ms; deep sleep
Y ms`. Un cambio de `periodo_s` sale como `RUMBA: Periodo cambiado a N s` en
el siguiente despertar. En modo continuo sale al instante como `TB_HTTP:
Periodo cambiado a N s`.

Si `idf.py flash` no conecta porque el ESP32 está dormido: mantener BOOT,
pulsar RST y repetir.

Sin ESP32 se puede comprobar el servidor desde el PC:

```bash
curl -X POST http://eu.thingsboard.cloud/api/v1/<token>/telemetry \
  -H "Content-Type: application/json" -d '{"luz": 42}'
```

`HTTP 401` en el log → token o servidor incorrectos.

## Enlaces

- ThingsBoard, HTTP Device API: https://thingsboard.io/docs/reference/http-api/
- ThingsBoard, atributos por HTTP (long polling): https://thingsboard.io/docs/reference/http-api/attributes/
- ThingsBoard, MQTT Device API: https://thingsboard.io/docs/reference/mqtt-api/
- Telegram, tutorial de bots: https://core.telegram.org/bots/tutorial
- Llamada a la API de Telegram para un canal: https://help.nethunt.com/en/articles/6253243-how-to-make-an-api-call-to-the-telegram-channel
- ESP-IDF `esp_http_client`: https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_http_client.html
