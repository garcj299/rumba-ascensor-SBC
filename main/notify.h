/*
 * Avisos para Telegram. Cada aviso sale una sola vez a ThingsBoard como una
 * telemetria suelta, {"mensaje":"..."}, y una rule chain de ThingsBoard lo
 * reenvia a Telegram (ver docs/manual-tecnico.md). No pasa por la tabla de telemetry.h:
 * esa se envia entera cada periodo, y el aviso saldria repetido.
 *
 * Los avisos esperan en una cola y los envia, en orden, su propia tarea:
 * notify_send() vuelve al momento y se puede llamar desde cualquier tarea.
 */
#pragma once

#include <stdbool.h>

/* Bytes maximos de un aviso, con el '\0' (UTF-8: una tilde ocupa 2). */
#define NOTIFY_TEXT_MAX 192

/* Lanza la tarea que envia los avisos. Con la WiFi conectada, despues de
 * tb_http_start(). */
void notify_start(void);

/* Pone text en la cola (cortado a NOTIFY_TEXT_MAX - 1 bytes). false si aun no
 * se ha llamado a notify_start() o la cola esta llena: el aviso se pierde. */
bool notify_send(const char *text);
