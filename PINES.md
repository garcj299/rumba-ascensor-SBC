# Conexiones al ESP32

## OLED SSD1306 (I2C, 128x64)

| Pin de la pantalla | ESP32 |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO21 |
| SCL | GPIO22 |

## Sensor de proximidad infrarrojo FC-51 (OKY3127)

Salida digital: nivel bajo cuando detecta un obstáculo (2-30 cm, se ajusta
con el potenciómetro). Se alimenta a 3V3 para que OUT no pase de 3,3 V.

| Pin del sensor | ESP32 |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| OUT | GPIO27 |

Sin resistencias ni otros componentes: OUT va directo al GPIO (lo permite el
datasheet). El firmware activa además el pull-up interno del GPIO27. Si la
polaridad resultara ser la contraria (OUT alto con obstáculo), se cambia la
opción `RUMBA_IR_ACTIVE_LOW` en menuconfig.

## Zumbador KEPO KPMB-G2303L

Zumbador magnético activo: suena (tono continuo, ~400 Hz) mientras su entrada
está a nivel alto. 2-5 V, 25 mA como máximo, así que va directo al GPIO con la
fuerza de salida al máximo (`GPIO_DRIVE_CAP_3`). Respetar la polaridad.

| Pin del zumbador | ESP32 |
| --- | --- |
| + | GPIO25 |
| − | GND |

## Lector RFID RC522 (MFRC522, 13,56 MHz)

Módulo RFID-RC522 (placa azul). Va por SPI al bus VSPI del ESP32, sin
conversor: trabaja a 3,3 V igual que el ESP32. Se alimenta **solo a 3V3**: el
módulo no lleva regulador y a 5 V se daña. Lee etiquetas ISO 14443A (Mifare
Classic 1K, Ultralight, NTAG213/215/216); las de 125 kHz no sirven.

| Pin del lector | ESP32 |
| --- | --- |
| 3.3V | 3V3 |
| GND | GND |
| SCK | GPIO18 |
| MISO | GPIO19 |
| MOSI | GPIO23 |
| SDA (CS) | GPIO5 |
| RST | GPIO4 |
| IRQ | sin conectar |

GPIO5 es un pin de arranque (strapping) del ESP32. Como CS no molesta, porque
el lector no lo fuerza durante el arranque.

Los pines se cambian en menuconfig (`RUMBA_RFID_*_GPIO`). El bus es VSPI
(`SPI3_HOST`) y lo inicia la librería.

### Etiquetas (13,56 MHz)

| Etiqueta | Dónde va | UID |
| --- | --- | --- |
| `EXTERIOR` | Puerta exterior del ascensor | `A3:84:43:80` |
| `INTERIOR` | Dentro de la cabina | `F3:E0:45:80` |

Las aprende el firmware solo: la primera que lee es la exterior y la
segunda la interior (ver el
[manual técnico](docs/manual-tecnico.md)).

Datasheets en `docs/datasheets/`.
