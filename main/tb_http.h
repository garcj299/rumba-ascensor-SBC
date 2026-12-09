/*
 * Envio de la telemetria a ThingsBoard por HTTP (device API):
 *   POST http://<host>/api/v1/<token>/telemetry   {"periodo_actual": S, ...}
 * Lo que se envia lo deciden los demas modulos con telemetry_set_*()
 * (telemetry.h): cada periodo sale la tabla entera en un solo JSON.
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

/* Lanza la tarea que envia la telemetria cada periodo (al principio
 * CONFIG_TB_PERIOD_S). Siempre incluye "periodo_actual", el periodo en uso,
 * que confirma en ThingsBoard un cambio de periodo_s. */
void tb_http_start(void);

/* Cambia el periodo de envio (s) y lo aplica ya, sin esperar a que acabe el
 * periodo anterior. Devuelve false si esta fuera de [TB_PERIOD_MIN_S, TB_PERIOD_MAX_S]. */
bool tb_http_set_period(int seconds);

/* Modo ahorro: con on, el periodo en uso pasa a ser el mayor entre el de
 * periodo_s y CONFIG_RUMBA_POWER_TB_PERIOD_S; sin el, vuelve a periodo_s.
 * "periodo_actual" dice siempre el que se esta usando. Se aplica en el
 * siguiente envio (tb_http_send_now() lo adelanta). */
void tb_http_set_saving(bool on);

/* Pide un envio ya, sin esperar al final del periodo (p. ej. tras un cambio de
 * estado). No espera a que salga. Antes de tb_http_start() no hace nada. */
void tb_http_send_now(void);

/* Envia una telemetria cualquiera (json ya formado) y espera la respuesta.
 * Devuelve true si ThingsBoard contesto 200. */
bool tb_http_send_telemetry(const char *json);
