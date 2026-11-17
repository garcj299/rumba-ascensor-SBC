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

## Zumbador KEPO KPMB-G2303L

Zumbador magnético activo: suena (tono continuo, ~400 Hz) mientras su entrada
está a nivel alto. 2-5 V, 25 mA como máximo, así que va directo al GPIO con la
fuerza de salida al máximo (`GPIO_DRIVE_CAP_3`). Respetar la polaridad.

| Pin del zumbador | ESP32 |
| --- | --- |
| + | GPIO25 |
| − | GND |

## Lector RFID Eccel RS232-B1 (13,56 MHz)

Habla RS232 con niveles reales (positivos y negativos), así que va a la UART2
del ESP32 a través de un conversor MAX3232. Se alimenta a 5 V (VIN admite
4,5-25 V).

| Lector (J1/J2) | Conversor MAX3232 | ESP32 |
| --- | --- | --- |
| VIN | — | 5V (VIN) |
| RS232 TX | entrada RS232 (R1IN) → R1OUT | GPIO16 (RX2) |
| RS232 RX | salida RS232 (T1OUT) ← T1IN | GPIO17 (TX2) |
| GND | GND | GND |

El conversor MAX3232 se alimenta a 3V3 (VCC) y GND.

Datasheets en `docs/datasheets/`.
