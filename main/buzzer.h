/*
 * Zumbador KEPO KPMB-G2303L (activo, magnetico) en CONFIG_RUMBA_BUZZER_GPIO.
 * Suena mientras el pin esta a nivel alto; no se puede cambiar ni el tono ni
 * el volumen, solo el ritmo (ver buzzer_pattern.h).
 *
 * Los patrones suenan en su propia tarea: buzzer_play() vuelve al momento y
 * se puede llamar desde cualquier tarea. Con RUMBA_USE_BUZZER desactivado
 * (menuconfig) no hace nada.
 */
#pragma once

#include "buzzer_pattern.h"

/* Configura el pin (apagado) y lanza la tarea. Una sola vez, al principio de
 * app_main. */
void buzzer_init(void);

/* Hace sonar el patron p. Si ya sonaba otro, lo corta y empieza este. Antes
 * de buzzer_init() no hace nada. */
void buzzer_play(buzzer_pattern_t p);
