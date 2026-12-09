/*
 * Ahorro de energia, sin deep sleep: el robot tiene que atender ordenes en
 * cualquier momento, asi que la WiFi no se apaga nunca.
 *
 * Siempre (si CONFIG_PM_ENABLE): la CPU baja de CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ
 * a 80 MHz cuando no hay nada que hacer (DFS, escalado dinamico de
 * frecuencia), y la radio WiFi duerme entre balizas del punto de acceso
 * (modem sleep). Sin light sleep: el ESP32 nunca deja de correr.
 *
 * Modo ahorro (CONFIG_RUMBA_POWER_SAVE): lo decide la mision (mission.c)
 * tras CONFIG_RUMBA_POWER_IDLE_S sin ordenes en INACTIVO o REPOSO, o a mano
 * con el RPC "ahorro". power_set_saving() apaga lo que no hace falta
 * mientras el robot espera: la OLED, el lector RFID y la lectura del FC-51,
 * y alarga el periodo de la telemetria. Clave "ahorro" en la telemetria.
 */
#pragma once

#include <stdbool.h>

/* DFS y clave "ahorro" a false. Una sola vez, al principio de app_main. */
void power_init(void);

/* Modem sleep de la WiFi. Despues de conectar en modo cliente (STA). Desde
 * ahi se permite el modo ahorro: en modo AP la OLED tiene que seguir
 * ensenando como configurar la WiFi. */
void power_wifi_start(void);

/* true si se puede entrar en modo ahorro (WiFi conectada en modo cliente). */
bool power_saving_allowed(void);

/* Entra (on) o sale del modo ahorro: OLED, RC522, FC-51 y periodo de la
 * telemetria, y envia la clave "ahorro" al momento. No bloquea: el lector
 * se apaga y se enciende en su propia tarea. */
void power_set_saving(bool on);
