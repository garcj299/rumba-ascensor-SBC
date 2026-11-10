# Conexiones al ESP32

## OLED SSD1306 (I2C, 128x64)

| Pin de la pantalla | ESP32 |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO21 |
| SCL | GPIO22 |

## LDR (divisor de tensión con una resistencia de ~10 kΩ)

| Punto del circuito | ESP32 |
| --- | --- |
| Extremo libre de la LDR | 3V3 |
| Unión de la LDR y la resistencia | GPIO34 |
| Extremo libre de la resistencia | GND |

## Sin pin asignado todavía

Componentes del anteproyecto que aún no están en el código:

- Sensor infrarrojo/óptico de distancia
- Lector NFC/RFID
- Zumbador
