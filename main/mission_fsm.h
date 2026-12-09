/*
 * Maquina de estados de la mision: el robot se pone en marcha en el bajo
 * (piso 0) y, cada vez que se le ordena ir a un piso, va al ascensor, lo
 * llama, mira si la cabina esta libre, entra, pide el piso, viaja, espera a
 * que se abra la puerta y sale. Al terminar se queda en REPOSO en ese piso,
 * listo para el siguiente.
 *
 *   INACTIVO --(orden "iniciar": piso actual = 0)--> REPOSO
 *   REPOSO --(orden "iniciar")--> REPOSO, otra vez en el piso 0
 *   REPOSO --(orden "irPiso" N, N distinto del actual)--> HACIA_ASCENSOR
 *   HACIA_ASCENSOR --(etiqueta EXTERIOR)--> EN_PUERTA
 *   EN_PUERTA --(IR bloqueado = puerta cerrada; llama al ascensor)-->
 *   ESPERANDO_ASCENSOR --(IR libre = puerta abierta)--> INSPECCION
 *   INSPECCION --(IR libre durante inspect_ms)--> ENTRANDO
 *              --(IR bloqueado = alguien dentro)--> CABINA_OCUPADA
 *   CABINA_OCUPADA --(retry_ms)--> EN_PUERTA
 *   ENTRANDO --(etiqueta INTERIOR; solicitud de destino)--> VIAJANDO
 *   VIAJANDO --(floor_ms por piso de diferencia; llega)--> ESPERANDO_APERTURA
 *   ESPERANDO_APERTURA --(IR bloqueado, al llegar o despues, y luego libre =
 *                        la puerta estaba cerrada y se ha abierto)--> SALIDA
 *   SALIDA --(IR bloqueado = alguien en la salida)--> OBSTACULO_SALIDA
 *          --(etiqueta EXTERIOR = fuera, en el piso destino)--> REPOSO
 *   OBSTACULO_SALIDA --(IR libre)--> SALIDA
 *
 * Bloqueos (max_tries intentos, 3 por defecto):
 *   - Al entrar, cada cabina ocupada es un intento fallido. Al llegar a
 *     max_tries, en vez de CABINA_OCUPADA, bloqueo.
 *   - Al salir, cada block_ms seguidos en OBSTACULO_SALIDA son un intento
 *     fallido (un obstaculo mas corto no cuenta). Al llegar a max_tries,
 *     bloqueo.
 *   Con un bloqueo el viaje se aborta y el robot vuelve a la base (piso 0):
 *   si fue al entrar, desde la puerta (EN_PUERTA, llama otra vez al ascensor
 *   para ir al 0); si fue al salir, desde dentro de la cabina (ENTRANDO con
 *   destino 0: la etiqueta INTERIOR, la solicitud de destino y VIAJANDO con
 *   su tiempo, como en un viaje normal). Si ya esta en el 0, o se bloquea otra vez en la
 *   vuelta, aborta del todo: REPOSO donde este. Hay que intentarlo mas tarde
 *   (solo se avisa; no se reintenta solo).
 *
 * El piso actual pasa a ser el destino al llegar (fin de VIAJANDO).
 *
 * Los estados que esperan algo de fuera (HACIA_ASCENSOR, EN_PUERTA,
 * ESPERANDO_ASCENSOR, ENTRANDO, ESPERANDO_APERTURA, SALIDA y
 * OBSTACULO_SALIDA) se abortan tras timeout_ms: vuelta a REPOSO con un
 * pitido de error. La orden "cancelar" vuelve a REPOSO desde cualquier
 * estado de un viaje, y "pausa" congela el viaje (entradas ignoradas,
 * tiempos parados) hasta reanudarlo.
 *
 * El robot no tiene motores: los desplazamientos los hace una persona, y las
 * etiquetas y el IR los confirman. El ascensor no existe: la llamada, la
 * solicitud de destino y la llegada son mensajes, y el piso actual lo lleva
 * esta maquina, no el ascensor.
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
    MISSION_INACTIVO = 0, /* aun sin "iniciar": no sabe en que piso esta */
    MISSION_REPOSO,
    MISSION_HACIA_ASCENSOR,
    MISSION_EN_PUERTA,
    MISSION_ESPERANDO_ASCENSOR,
    MISSION_INSPECCION,
    MISSION_CABINA_OCUPADA,
    MISSION_ENTRANDO,
    MISSION_VIAJANDO,
    MISSION_ESPERANDO_APERTURA,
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

/* Por que se ha entrado en REPOSO. */
typedef enum {
    MISSION_END_NONE = 0,
    MISSION_END_INICIADA,   /* orden "iniciar": piso actual puesto a 0 */
    MISSION_END_COMPLETADA, /* ha llegado y ha salido de la cabina */
    MISSION_END_CANCELADA,
    MISSION_END_TIEMPO,     /* timeout en end_state */
    MISSION_END_BASE,       /* de vuelta en la base (piso 0) tras un bloqueo */
    MISSION_END_BLOQUEADO,  /* bloqueo sin poder volver a la base */
} mission_end_t;

/* Que ha pasado con un bloqueo (max_tries intentos fallidos). */
typedef enum {
    MISSION_BLOCK_NONE = 0,
    MISSION_BLOCK_VUELTA, /* viaje abortado; vuelve a la base (piso 0) */
    MISSION_BLOCK_ABORTO, /* ya en el 0 o ya volvia: se queda donde esta */
} mission_block_t;

/* Respuesta a la orden "irPiso". */
typedef enum {
    MISSION_GO_OK = 0,
    MISSION_GO_NO_INICIADA, /* falta la orden "iniciar" */
    MISSION_GO_EN_CURSO,    /* ya hay un viaje */
    MISSION_GO_FUERA,       /* piso fuera de 0..max_floor */
    MISSION_GO_MISMO_PISO,  /* ya esta en ese piso */
} mission_go_t;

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
    uint32_t floor_ms;       /* viaje por cada piso de diferencia (simulado) */
    uint32_t timeout_ms;     /* maximo en un estado que espera algo de fuera */
    uint32_t beep_repeat_ms; /* cada cuanto se repite el pitido de obstaculo */
    uint32_t block_ms;       /* obstaculo seguido en la salida = un intento fallido */
    int max_tries;           /* intentos fallidos al entrar o salir antes del bloqueo */
} mission_timing_t;

typedef struct {
    mission_timing_t timing;
    int max_floor;        /* pisos validos: 0..max_floor */
    mission_state_t state;
    mission_state_t prev; /* estado del que se vino */
    int current;          /* piso actual (valido desde "iniciar") */
    int origin;           /* piso de salida del viaje en curso */
    int floor;            /* piso destino del viaje en curso (o del ultimo) */
    uint32_t travel_ms;   /* duracion del viaje en curso */
    bool door_closed;     /* ESPERANDO_APERTURA: ya ha visto la puerta cerrada */
    uint32_t since_ms;    /* cuando se entro en state (corrido al reanudar) */
    uint32_t last_beep_ms;
    bool paused;
    uint32_t paused_at_ms;
    int trip_floor;        /* destino pedido con "irPiso" (no cambia al volver a la base) */
    int tries;             /* intentos fallidos al entrar o al salir, en esta fase */
    uint32_t try_since_ms; /* OBSTACULO_SALIDA: desde cuando cuenta el intento */
    bool returning;        /* volviendo a la base tras un bloqueo */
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
    mission_state_t end_state;   /* con MISSION_END_TIEMPO o _CANCELADA: donde */
    mission_beep_t beep;
    mission_block_t block; /* bloqueo en este paso */
    bool block_exiting;    /* con block: al salir (si no, al entrar) */
    bool block_returning;  /* con block: ya estaba volviendo a la base */
    int try_failed;        /* intento de salida fallido n.o N (sin bloqueo aun); 0 = no */
} mission_output_t;

/* Deja la maquina en INACTIVO. Pisos validos: 0..max_floor. */
void mission_fsm_init(mission_fsm_t *m, const mission_timing_t *timing, int max_floor);

/* true si hay un viaje en curso (ni INACTIVO ni REPOSO). */
bool mission_fsm_busy(const mission_fsm_t *m);

/* Orden "iniciar": REPOSO en el piso 0, desde INACTIVO o desde REPOSO.
 * false (sin cambios) si hay un viaje en curso. */
bool mission_fsm_begin(mission_fsm_t *m, uint32_t now_ms, mission_output_t *out);

/* Orden "irPiso": empieza un viaje del piso actual al floor. Si no es
 * MISSION_GO_OK, no cambia nada. */
mission_go_t mission_fsm_go(mission_fsm_t *m, int floor, uint32_t now_ms, mission_output_t *out);

/* Orden "cancelar": vuelve a REPOSO (el piso actual no cambia). false (sin
 * cambios) si no hay viaje en curso. */
bool mission_fsm_cancel(mission_fsm_t *m, uint32_t now_ms, mission_output_t *out);

/* Orden "pausa": pausa o reanuda. false (sin cambios) si no hay viaje en
 * curso. Devuelve en *paused como queda. */
bool mission_fsm_toggle_pause(mission_fsm_t *m, uint32_t now_ms, bool *paused);

/* Un paso: mira las entradas y el tiempo y, como mucho, cambia de estado una
 * vez. Pausada, en INACTIVO o en REPOSO no hace nada. */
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

/* Mensaje para Telegram de un bloqueo o de un intento de salida fallido
 * (out->block, out->try_failed), en UTF-8. false (y buf vacio) si no hay. Va
 * antes que el de la comunicacion con el ascensor y el del estado. */
bool mission_text_block(const mission_fsm_t *m, const mission_output_t *out, char *buf,
                        size_t len);

/* Mensaje para Telegram de la comunicacion e con el ascensor. false (y buf
 * vacio) con MISSION_ELEVATOR_NONE. */
bool mission_text_elevator(const mission_fsm_t *m, mission_elevator_t e, char *buf, size_t len);
