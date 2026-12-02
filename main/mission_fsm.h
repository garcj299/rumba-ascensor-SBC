/*
 * Maquina de estados de la mision: el robot va al ascensor, lo llama, mira
 * si la cabina esta libre, entra, pide el piso destino, viaja y sale.
 *
 *   REPOSO --(orden "mision")--> HACIA_ASCENSOR --(etiqueta EXTERIOR)-->
 *   EN_PUERTA --(IR bloqueado = puerta cerrada; llama al ascensor)-->
 *   ESPERANDO_ASCENSOR --(IR libre = puerta abierta)--> INSPECCION
 *   INSPECCION --(IR libre durante inspect_ms)--> ENTRANDO
 *              --(IR bloqueado = alguien dentro)--> CABINA_OCUPADA
 *   CABINA_OCUPADA --(retry_ms)--> EN_PUERTA
 *   ENTRANDO --(etiqueta INTERIOR; solicitud de destino)--> VIAJANDO
 *   VIAJANDO --(travel_ms; el ascensor abre en destino)--> SALIDA
 *   SALIDA --(IR bloqueado = alguien en la salida)--> OBSTACULO_SALIDA
 *          --(etiqueta EXTERIOR = fuera, en el piso destino)--> REPOSO
 *   OBSTACULO_SALIDA --(IR libre)--> SALIDA
 *
 * Los estados que esperan algo de fuera (HACIA_ASCENSOR, EN_PUERTA,
 * ESPERANDO_ASCENSOR, ENTRANDO, SALIDA y OBSTACULO_SALIDA) se abortan tras
 * timeout_ms: vuelta a REPOSO con un pitido de error. La orden "cancelar"
 * vuelve a REPOSO desde cualquier estado, y "pausa" congela la mision
 * (entradas ignoradas, tiempos parados) hasta reanudarla.
 *
 * El robot no tiene motores: los desplazamientos los hace una persona, y las
 * etiquetas y el IR los confirman. El ascensor no existe: la llamada, la
 * solicitud de destino y la llegada son mensajes.
 *
 * Sin dependencias del ESP32: se prueba en el PC. Quien lo usa (mission.c)
 * le pasa las lecturas y la hora, y hace lo que diga mission_output_t.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rfid_tags.h"

typedef enum {
    MISSION_REPOSO = 0,
    MISSION_HACIA_ASCENSOR,
    MISSION_EN_PUERTA,
    MISSION_ESPERANDO_ASCENSOR,
    MISSION_INSPECCION,
    MISSION_CABINA_OCUPADA,
    MISSION_ENTRANDO,
    MISSION_VIAJANDO,
    MISSION_SALIDA,
    MISSION_OBSTACULO_SALIDA,
    MISSION_STATE_COUNT
} mission_state_t;

/* Comunicacion con el ascensor (simulada: solo es un mensaje). */
typedef enum {
    MISSION_ELEVATOR_NONE = 0,
    MISSION_ELEVATOR_LLAMADA, /* robot -> ascensor: ven a esta planta */
    MISSION_ELEVATOR_DESTINO, /* robot -> ascensor: llevame al piso N */
    MISSION_ELEVATOR_LLEGADA, /* ascensor -> robot: en el piso N, abro */
} mission_elevator_t;

/* Por que se ha vuelto a REPOSO. */
typedef enum {
    MISSION_END_NONE = 0,
    MISSION_END_COMPLETADA,
    MISSION_END_CANCELADA,
    MISSION_END_TIEMPO, /* timeout en end_state */
} mission_end_t;

/* Pitido que hay que dar (los mismos valores que buzzer_pattern_t). */
typedef enum {
    MISSION_BEEP_NONE = -1,
    MISSION_BEEP_AVISO = 0,
    MISSION_BEEP_ENTRADA,
    MISSION_BEEP_OBSTACULO,
    MISSION_BEEP_ERROR,
} mission_beep_t;

typedef struct {
    uint32_t inspect_ms;     /* IR libre seguido para dar la cabina por vacia */
    uint32_t retry_ms;       /* espera tras ver la cabina ocupada */
    uint32_t travel_ms;      /* lo que tarda el viaje (fijo, simulado) */
    uint32_t timeout_ms;     /* maximo en un estado que espera algo de fuera */
    uint32_t beep_repeat_ms; /* cada cuanto se repite el pitido de obstaculo */
} mission_timing_t;

typedef struct {
    mission_timing_t timing;
    mission_state_t state;
    mission_state_t prev; /* estado del que se vino */
    int floor;            /* piso destino */
    uint32_t since_ms;    /* cuando se entro en state (corrido al reanudar) */
    uint32_t last_beep_ms;
    bool paused;
    uint32_t paused_at_ms;
} mission_fsm_t;

/* Lo que se ha leido desde el paso anterior. */
typedef struct {
    bool ir_blocked; /* el FC-51 ve algo (ya con antirrebote) */
    bool tag_read;   /* se ha leido una etiqueta */
    rfid_tag_t tag;  /* cual, si tag_read */
} mission_inputs_t;

/* Lo que hay que hacer tras un paso o una orden. */
typedef struct {
    bool changed;                /* se ha entrado en m->state: avisar */
    mission_elevator_t elevator; /* mensaje con el ascensor, antes que el de estado */
    mission_end_t end;           /* con changed y REPOSO: por que */
    mission_state_t end_state;   /* con MISSION_END_TIEMPO: donde se agoto */
    mission_beep_t beep;
} mission_output_t;

void mission_fsm_init(mission_fsm_t *m, const mission_timing_t *timing);

/* Orden "mision": empieza una mision al piso floor. false (sin cambios) si
 * ya hay una en curso. */
bool mission_fsm_start(mission_fsm_t *m, int floor, uint32_t now_ms, mission_output_t *out);

/* Orden "cancelar": vuelve a REPOSO. false (sin cambios) si ya estaba. */
bool mission_fsm_cancel(mission_fsm_t *m, uint32_t now_ms, mission_output_t *out);

/* Orden "pausa": pausa o reanuda. false (sin cambios) si no hay mision en
 * curso. Devuelve en *paused como queda. */
bool mission_fsm_toggle_pause(mission_fsm_t *m, uint32_t now_ms, bool *paused);

/* Un paso: mira las entradas y el tiempo y, como mucho, cambia de estado una
 * vez. Pausada no hace nada. */
void mission_fsm_step(mission_fsm_t *m, const mission_inputs_t *in, uint32_t now_ms,
                      mission_output_t *out);

/* "REPOSO", "HACIA_ASCENSOR"... (para el log y la telemetria). */
const char *mission_state_name(mission_state_t s);

/* Nombre corto para la OLED (ASCII, hasta 16 caracteres). */
const char *mission_state_label(mission_state_t s);

/* Mensaje para Telegram del estado en que se acaba de entrar (m->state), en
 * UTF-8. Usa out->end y out->end_state si es REPOSO. */
void mission_text_state(const mission_fsm_t *m, const mission_output_t *out, char *buf,
                        size_t len);

/* Mensaje para Telegram de la comunicacion e con el ascensor. false (y buf
 * vacio) con MISSION_ELEVATOR_NONE. */
bool mission_text_elevator(mission_elevator_t e, int floor, char *buf, size_t len);
