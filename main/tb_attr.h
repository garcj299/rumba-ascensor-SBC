/*
 * Comunicacion ThingsBoard -> ESP32 por HTTP, sin MQTT:
 * el atributo compartido "periodo_s" del device fija el periodo de envio.
 *   Al arrancar:  GET /api/v1/<token>/attributes?sharedKeys=periodo_s
 *                 -> {"shared":{"periodo_s":5}}
 *   Despues, long polling:
 *                 GET /api/v1/<token>/attributes/updates?timeout=20000
 *                 -> 200 {"shared":{"periodo_s":2}} si cambia, 408 si no
 */
#pragma once

#include <stdbool.h>

/* Lanza la tarea que lee periodo_s y escucha sus cambios. Llamar despues de
 * tb_http_start(). */
void tb_attr_start(void);

/* Una sola lectura de periodo_s (para el modo deep sleep). Devuelve su valor,
 * sin comprobar el rango, o -1 si no se pudo leer. */
int tb_attr_fetch_period(void);

/* Lee los atributos compartidos keys ("a,b,c") del device y deja la respuesta
 * ({"shared":{...}}, terminada en '\0') en body. Devuelve false si falla la
 * peticion o ThingsBoard no contesta 200. */
bool tb_attr_get_shared(const char *keys, char *body, int body_len);
