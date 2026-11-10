/*
 * Monitorizacion de la LDR: lectura por ADC y salida por consola y por el OLED
 * SSD1306 (I2C). El OLED esta activado por defecto (menuconfig ->
 * Rumba Ascensor - ThingsBoard + OTA -> Usar pantalla OLED).
 */
#pragma once

/* Inicializa ADC (y OLED si esta activado) y lanza la tarea que lee la LDR cada 500 ms. */
void ldr_monitor_start(void);

/* Ultima lectura bruta de la LDR (0-4095), o -1 si aun no hay ninguna. */
int ldr_monitor_get_raw(void);

/* Ultima lectura normalizada a 0-100 (0 = oscuridad, 100 = maxima luz), o -1
 * si aun no hay ninguna. Es lo que se envia a ThingsBoard. */
int ldr_monitor_get_percent(void);

/* Para el modo deep sleep, sin tarea: abre el ADC, hace una medida (media de
 * unas pocas lecturas), lo cierra y devuelve la luz en 0-100. */
int ldr_monitor_read_percent(void);
