/*
 * La mision en el ESP32: mueve la maquina de estados de mission_fsm.h con
 * las lecturas del FC-51 (ir_sensor) y del lector RFID (rfid), cada 50 ms, en
 * su propia tarea.
 *
 * En cada cambio de estado: aviso a Telegram (notify), clave "estado" en la
 * telemetria (enviada al momento), pantalla en la OLED y linea en el log. La
 * llamada al ascensor, la solicitud de destino y la llegada mandan un aviso
 * mas cada una. Tiempos en menuconfig (RUMBA_MISSION_*).
 *
 * Las ordenes llegan por RPC desde el dashboard (tb_rpc.c). Las funciones de
 * abajo se pueden llamar desde cualquier tarea.
 */
#pragma once

#include <stdbool.h>

/* Deja la mision en REPOSO y lanza su tarea. Una sola vez, en app_main,
 * despues de ir_sensor_init() y rfid_init(). */
void mission_init(void);

/* Empieza una mision al piso floor. false si ya hay una en curso. */
bool mission_start(int floor);

/* Cancela la mision en curso. false si no habia ninguna. */
bool mission_cancel(void);

/* Pausa la mision en curso o la reanuda; en *paused, como queda. false si no
 * hay mision en curso. */
bool mission_toggle_pause(bool *paused);
