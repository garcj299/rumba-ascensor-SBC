/*
 * Envio de la LDR a ThingsBoard por HTTP (device API):
 *   POST http://<host>/api/v1/<token>/telemetry   {"luz": N, "periodo_actual": S}
 * Servidor, token y periodo inicial: `idf.py menuconfig` -> "Rumba Ascensor - ThingsBoard + OTA".
 * El periodo se cambia en caliente desde ThingsBoard (ver tb_attr.h).
 */
#pragma once

#include <stdbool.h>
#include "sdkconfig.h"

/* HTTP sin TLS (puerto 80): ThingsBoard lo acepta y nos ahorra certificados. */
#define TB_API_URL "http://" CONFIG_TB_HOST "/api/v1/" CONFIG_TB_TOKEN

#define TB_PERIOD_MIN_S 1
#define TB_PERIOD_MAX_S 60

/* Lanza la tarea que envia la ultima lectura de la LDR cada periodo
 * (al principio CONFIG_TB_PERIOD_S). */
void tb_http_start(void);

/* Cambia el periodo de envio (s) y lo aplica ya, sin esperar a que acabe el
 * periodo anterior. Devuelve false si esta fuera de [TB_PERIOD_MIN_S, TB_PERIOD_MAX_S]. */
bool tb_http_set_period(int seconds);

/* Envia una telemetria {"luz": luz, "periodo_actual": period_s} y espera la
 * respuesta. Devuelve true si ThingsBoard contesto 200. */
bool tb_http_send(int luz, int period_s);

/* Envia una telemetria cualquiera (json ya formado) y espera la respuesta.
 * Devuelve true si ThingsBoard contesto 200. */
bool tb_http_send_telemetry(const char *json);
