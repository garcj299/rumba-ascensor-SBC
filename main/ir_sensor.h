/*
 * Sensor de proximidad infrarrojo FC-51 en CONFIG_RUMBA_IR_GPIO. Su salida es
 * digital: obstaculo mas cerca del umbral del potenciometro, o no. No mide
 * distancias. Un solo sensor frontal: mira la cabina antes de entrar y la
 * salida al llegar.
 *
 * Una tarea lo lee cada 20 ms con antirrebote (ir_debounce.h). En cada
 * cambio lo apunta en el log y pone la clave "obstaculo" de la telemetria y la
 * envia al momento. Los pitidos los decide la mision (mission.c). Con
 * RUMBA_USE_IR desactivado no hace nada y nunca hay obstaculo.
 */
#pragma once

#include <stdbool.h>

/* Configura el pin, lee el estado inicial y lanza la tarea. Una sola vez, al
 * principio de app_main. */
void ir_sensor_init(void);

/* true si ahora mismo hay un obstaculo (ya con antirrebote). Se puede llamar
 * desde cualquier tarea. */
bool ir_sensor_blocked(void);
