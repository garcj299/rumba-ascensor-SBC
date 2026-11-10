/*
 * Hora real por SNTP (Simple Network Time Protocol) con la zona horaria de
 * Madrid. El ESP32 no tiene reloj con pila: arranca creyendo que es 1970 hasta
 * la primera sincronizacion. La zona horaria y SNTP afectan a todo el sistema
 * (time(), localtime_r()), asi que se configuran una vez, al conectar la WiFi
 * en modo cliente, y no dentro de quien usa la hora.
 */
#pragma once

#include <stdbool.h>

#define TIME_SYNC_SERVER "pool.ntp.org"

/* Pone la zona horaria de Madrid y arranca SNTP (se resincroniza solo cada
 * hora, CONFIG_LWIP_SNTP_UPDATE_DELAY). Devuelve false si SNTP no pudo
 * arrancar; time_sync_wait() lo reintenta. Llamarla otra vez no hace nada. */
bool time_sync_start(void);

/* Espera hasta timeout_ms a la siguiente sincronizacion (la primera vez, a la
 * primera; si ya llego, vuelve al momento). Devuelve true si llego. Si SNTP no
 * esta arrancado, lo reintenta y, si sigue sin arrancar, igualmente tarda
 * timeout_ms en volver: un bucle que la llame no gira sin pausa. */
bool time_sync_wait(int timeout_ms);
