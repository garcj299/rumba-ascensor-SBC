/*
 * La mision en el ESP32: mueve la maquina de estados de mission_fsm.h con
 * las lecturas del FC-51 (ir_sensor) y del lector RFID (rfid), cada 50 ms, en
 * su propia tarea.
 *
 * En cada cambio de estado: aviso a Telegram (notify), claves "estado" y
 * "piso_actual" en la telemetria (enviadas al momento), pantalla en la OLED
 * y linea en el log. La llamada al ascensor, la solicitud de destino y la
 * llegada mandan un aviso mas cada una. Tiempos y piso maximo en menuconfig
 * (RUMBA_MISSION_*).
 *
 * Las ordenes llegan por RPC desde el dashboard (tb_rpc.c). Las funciones de
 * abajo se pueden llamar desde cualquier tarea.
 *
 * Modo ahorro (power.h): tras CONFIG_RUMBA_POWER_IDLE_S sin ordenes ni
 * cambios de estado, en INACTIVO o REPOSO, la mision lo activa y lo avisa
 * por Telegram. Cualquier orden (mission_wake()) lo quita.
 */
#pragma once

#include <stdbool.h>

#include "mission_fsm.h"

/* Deja la mision en INACTIVO y lanza su tarea. Una sola vez, en app_main,
 * despues de ir_sensor_init() y rfid_init(). */
void mission_init(void);

/* Orden "iniciar": REPOSO en el piso 0. false si hay un viaje en curso. */
bool mission_begin(void);

/* Orden "irPiso": viaje del piso actual al floor. MISSION_GO_OK si ha
 * empezado; si no, por que no (y no cambia nada). */
mission_go_t mission_go(int floor);

/* Cancela el viaje en curso. false si no habia ninguno. */
bool mission_cancel(void);

/* Pausa el viaje en curso o lo reanuda; en *paused, como queda. false si no
 * hay viaje en curso. */
bool mission_toggle_pause(bool *paused);

/* Ha llegado una orden del dashboard (cualquiera menos "ahorro"): reinicia
 * la cuenta del modo ahorro y, si estaba en ahorro, lo quita. Llamarla antes
 * de atender la orden. */
void mission_wake(void);

/* Orden "ahorro": lo quita si estaba activo y lo activa si no; en *saving,
 * como queda. false (sin cambios) si hay un viaje en curso (o el modo ahorro
 * esta desactivado en menuconfig). */
bool mission_toggle_saving(bool *saving);
