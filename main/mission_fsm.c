#include "mission_fsm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void out_clear(mission_output_t *out)
{
    memset(out, 0, sizeof(*out));
    out->beep = MISSION_BEEP_NONE;
}

static void enter(mission_fsm_t *m, mission_state_t s, uint32_t now_ms, mission_output_t *out)
{
    m->prev = m->state;
    m->state = s;
    m->since_ms = now_ms;
    m->last_beep_ms = now_ms;
    m->try_since_ms = now_ms;
    m->door_closed = false;
    out->changed = true;
}

static void finish(mission_fsm_t *m, mission_end_t end, uint32_t now_ms, mission_output_t *out)
{
    out->end = end;
    out->end_state = m->state;
    m->paused = false;
    m->returning = false;
    m->tries = 0;
    enter(m, MISSION_REPOSO, now_ms, out);
}

/* max_tries intentos fallidos al entrar (exiting false) o al salir. Si no
 * esta en el 0 ni volvia ya, vuelve a la base; si no, aborta. */
static void blocked(mission_fsm_t *m, bool exiting, uint32_t now_ms, mission_output_t *out)
{
    out->block_exiting = exiting;
    out->block_returning = m->returning;
    out->beep = MISSION_BEEP_ERROR;
    m->tries = 0;
    if (m->returning || m->current == 0) {
        out->block = MISSION_BLOCK_ABORTO;
        finish(m, MISSION_END_BLOQUEADO, now_ms, out);
        return;
    }
    out->block = MISSION_BLOCK_VUELTA;
    m->returning = true;
    m->origin = m->current;
    m->floor = 0;
    m->travel_ms = m->timing.floor_ms * (uint32_t)m->current;
    if (exiting) {
        /* Sigue dentro de la cabina: nuevo destino el 0. Como al entrar,
         * la etiqueta INTERIOR confirma que esta dentro; entonces pide el
         * piso al ascensor y viaja con su tiempo (ENTRANDO -> VIAJANDO). */
        enter(m, MISSION_ENTRANDO, now_ms, out);
    } else {
        /* En la puerta: vuelve a llamar al ascensor, ahora para ir al 0. */
        enter(m, MISSION_EN_PUERTA, now_ms, out);
    }
}

static bool waits_outside(mission_state_t s)
{
    switch (s) {
    case MISSION_HACIA_ASCENSOR:
    case MISSION_EN_PUERTA:
    case MISSION_ESPERANDO_ASCENSOR:
    case MISSION_ENTRANDO:
    case MISSION_ESPERANDO_APERTURA:
    case MISSION_SALIDA:
    case MISSION_OBSTACULO_SALIDA:
        return true;
    default:
        return false;
    }
}

void mission_fsm_init(mission_fsm_t *m, const mission_timing_t *timing, int max_floor)
{
    memset(m, 0, sizeof(*m));
    m->timing = *timing;
    m->max_floor = max_floor;
    m->state = MISSION_INACTIVO;
    m->prev = MISSION_INACTIVO;
}

bool mission_fsm_busy(const mission_fsm_t *m)
{
    return m->state != MISSION_INACTIVO && m->state != MISSION_REPOSO;
}

bool mission_fsm_begin(mission_fsm_t *m, uint32_t now_ms, mission_output_t *out)
{
    out_clear(out);
    if (mission_fsm_busy(m)) {
        return false;
    }
    m->current = 0;
    m->origin = 0;
    m->floor = 0;
    m->paused = false;
    out->end = MISSION_END_INICIADA;
    out->end_state = m->state; /* INACTIVO: primer inicio; REPOSO: reinicio */
    enter(m, MISSION_REPOSO, now_ms, out);
    out->beep = MISSION_BEEP_AVISO;
    return true;
}

mission_go_t mission_fsm_go(mission_fsm_t *m, int floor, uint32_t now_ms, mission_output_t *out)
{
    out_clear(out);
    if (m->state == MISSION_INACTIVO) {
        return MISSION_GO_NO_INICIADA;
    }
    if (mission_fsm_busy(m)) {
        return MISSION_GO_EN_CURSO;
    }
    if (floor < 0 || floor > m->max_floor) {
        return MISSION_GO_FUERA;
    }
    if (floor == m->current) {
        return MISSION_GO_MISMO_PISO;
    }
    m->origin = m->current;
    m->floor = floor;
    m->trip_floor = floor;
    m->travel_ms = m->timing.floor_ms * (uint32_t)abs(floor - m->current);
    m->paused = false;
    m->returning = false;
    m->tries = 0;
    enter(m, MISSION_HACIA_ASCENSOR, now_ms, out);
    out->beep = MISSION_BEEP_AVISO;
    return MISSION_GO_OK;
}

bool mission_fsm_cancel(mission_fsm_t *m, uint32_t now_ms, mission_output_t *out)
{
    out_clear(out);
    if (!mission_fsm_busy(m)) {
        return false;
    }
    finish(m, MISSION_END_CANCELADA, now_ms, out);
    out->beep = MISSION_BEEP_AVISO;
    return true;
}

bool mission_fsm_toggle_pause(mission_fsm_t *m, uint32_t now_ms, bool *paused)
{
    if (!mission_fsm_busy(m)) {
        *paused = false;
        return false;
    }
    if (m->paused) {
        /* Los tiempos siguen donde se quedaron. */
        uint32_t stopped = now_ms - m->paused_at_ms;
        m->since_ms += stopped;
        m->last_beep_ms += stopped;
        m->try_since_ms += stopped;
        m->paused = false;
    } else {
        m->paused = true;
        m->paused_at_ms = now_ms;
    }
    *paused = m->paused;
    return true;
}

void mission_fsm_step(mission_fsm_t *m, const mission_inputs_t *in, uint32_t now_ms,
                      mission_output_t *out)
{
    out_clear(out);
    if (!mission_fsm_busy(m) || m->paused) {
        return;
    }
    const uint32_t elapsed = now_ms - m->since_ms;
    const bool tag_ext = in->tag_read && in->tag == RFID_TAG_EXTERIOR;
    const bool tag_int = in->tag_read && in->tag == RFID_TAG_INTERIOR;

    switch (m->state) {
    case MISSION_HACIA_ASCENSOR:
        if (tag_ext) {
            enter(m, MISSION_EN_PUERTA, now_ms, out);
            return;
        }
        break;
    case MISSION_EN_PUERTA:
        if (in->ir_blocked) { /* puerta cerrada: se llama al ascensor */
            out->elevator = MISSION_ELEVATOR_LLAMADA;
            enter(m, MISSION_ESPERANDO_ASCENSOR, now_ms, out);
            return;
        }
        break;
    case MISSION_ESPERANDO_ASCENSOR:
        if (!in->ir_blocked) { /* la puerta se ha abierto */
            enter(m, MISSION_INSPECCION, now_ms, out);
            return;
        }
        break;
    case MISSION_INSPECCION:
        if (in->ir_blocked) {
            m->tries++;
            if (m->tries >= m->timing.max_tries) {
                blocked(m, false, now_ms, out);
                return;
            }
            enter(m, MISSION_CABINA_OCUPADA, now_ms, out);
            out->beep = MISSION_BEEP_ERROR;
        } else if (elapsed >= m->timing.inspect_ms) {
            enter(m, MISSION_ENTRANDO, now_ms, out);
        }
        return;
    case MISSION_CABINA_OCUPADA:
        if (elapsed >= m->timing.retry_ms) {
            enter(m, MISSION_EN_PUERTA, now_ms, out);
        }
        return;
    case MISSION_ENTRANDO:
        if (tag_int) {
            m->tries = 0;
            out->elevator = MISSION_ELEVATOR_DESTINO;
            enter(m, MISSION_VIAJANDO, now_ms, out);
            out->beep = MISSION_BEEP_ENTRADA;
            return;
        }
        break;
    case MISSION_VIAJANDO:
        if (elapsed >= m->travel_ms) {
            m->current = m->floor;
            m->tries = 0; /* empiezan los intentos de salida */
            out->elevator = MISSION_ELEVATOR_LLEGADA;
            enter(m, MISSION_ESPERANDO_APERTURA, now_ms, out);
            m->door_closed = in->ir_blocked; /* ya cerrada al llegar */
        }
        return;
    case MISSION_ESPERANDO_APERTURA:
        /* Primero la puerta cerrada (IR bloqueado) y luego abierta (libre):
         * un IR libre sin haberla visto cerrada no cuenta. */
        if (in->ir_blocked) {
            m->door_closed = true;
        } else if (m->door_closed) {
            enter(m, MISSION_SALIDA, now_ms, out);
            return;
        }
        break;
    case MISSION_SALIDA:
        if (tag_ext) {
            finish(m, m->returning ? MISSION_END_BASE : MISSION_END_COMPLETADA, now_ms, out);
            out->beep = MISSION_BEEP_AVISO;
            return;
        }
        if (in->ir_blocked) {
            enter(m, MISSION_OBSTACULO_SALIDA, now_ms, out);
            out->beep = MISSION_BEEP_OBSTACULO;
            return;
        }
        break;
    case MISSION_OBSTACULO_SALIDA:
        if (!in->ir_blocked) {
            enter(m, MISSION_SALIDA, now_ms, out);
            return;
        }
        if (now_ms - m->try_since_ms >= m->timing.block_ms) {
            /* block_ms seguidos sin poder salir: un intento fallido. */
            m->try_since_ms = now_ms;
            m->tries++;
            if (m->tries >= m->timing.max_tries) {
                blocked(m, true, now_ms, out);
                return;
            }
            out->try_failed = m->tries;
            m->last_beep_ms = now_ms;
            out->beep = MISSION_BEEP_ERROR;
            break;
        }
        if (now_ms - m->last_beep_ms >= m->timing.beep_repeat_ms) {
            m->last_beep_ms = now_ms;
            out->beep = MISSION_BEEP_OBSTACULO;
        }
        break;
    default:
        return;
    }

    if (waits_outside(m->state) && elapsed >= m->timing.timeout_ms) {
        finish(m, MISSION_END_TIEMPO, now_ms, out);
        out->beep = MISSION_BEEP_ERROR;
    }
}

const char *mission_state_name(mission_state_t s)
{
    static const char *const names[MISSION_STATE_COUNT] = {
        [MISSION_INACTIVO] = "INACTIVO",
        [MISSION_REPOSO] = "REPOSO",
        [MISSION_HACIA_ASCENSOR] = "HACIA_ASCENSOR",
        [MISSION_EN_PUERTA] = "EN_PUERTA",
        [MISSION_ESPERANDO_ASCENSOR] = "ESPERANDO_ASCENSOR",
        [MISSION_INSPECCION] = "INSPECCION",
        [MISSION_CABINA_OCUPADA] = "CABINA_OCUPADA",
        [MISSION_ENTRANDO] = "ENTRANDO",
        [MISSION_VIAJANDO] = "VIAJANDO",
        [MISSION_ESPERANDO_APERTURA] = "ESPERANDO_APERTURA",
        [MISSION_SALIDA] = "SALIDA",
        [MISSION_OBSTACULO_SALIDA] = "OBSTACULO_SALIDA",
    };
    return (unsigned)s < MISSION_STATE_COUNT ? names[s] : "?";
}

const char *mission_state_label(mission_state_t s)
{
    static const char *const labels[MISSION_STATE_COUNT] = {
        [MISSION_INACTIVO] = "Sin iniciar",
        [MISSION_REPOSO] = "Reposo",
        [MISSION_HACIA_ASCENSOR] = "Al ascensor",
        [MISSION_EN_PUERTA] = "En la puerta",
        [MISSION_ESPERANDO_ASCENSOR] = "Esperando asc.",
        [MISSION_INSPECCION] = "Inspeccion",
        [MISSION_CABINA_OCUPADA] = "Cabina ocupada",
        [MISSION_ENTRANDO] = "Entrando",
        [MISSION_VIAJANDO] = "Viajando",
        [MISSION_ESPERANDO_APERTURA] = "Esperando puerta",
        [MISSION_SALIDA] = "Saliendo",
        [MISSION_OBSTACULO_SALIDA] = "Obstaculo",
    };
    return (unsigned)s < MISSION_STATE_COUNT ? labels[s] : "?";
}

/* "7 s" o "7,5 s" (decimas, con coma). */
static void format_seconds(uint32_t ms, char *buf, size_t len)
{
    if (ms % 1000 == 0) {
        snprintf(buf, len, "%u s", (unsigned)(ms / 1000));
    } else {
        snprintf(buf, len, "%u,%u s", (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 100));
    }
}

void mission_text_state(const mission_fsm_t *m, const mission_output_t *out, char *buf,
                        size_t len)
{
    const char *name = mission_state_name(m->state);
    const unsigned retry_s = (unsigned)(m->timing.retry_ms / 1000);
    const unsigned inspect_s = (unsigned)(m->timing.inspect_ms / 1000);
    const unsigned timeout_s = (unsigned)(m->timing.timeout_ms / 1000);

    switch (m->state) {
    case MISSION_REPOSO:
        if (out->end == MISSION_END_INICIADA) {
            if (out->end_state == MISSION_INACTIVO) {
                snprintf(buf, len, "%s: robot iniciado en el piso 0 (bajo). "
                         "Esperando a que le digan a qué piso ir.", name);
            } else {
                snprintf(buf, len, "%s: posición reiniciada, el robot está en el piso 0 (bajo).",
                         name);
            }
        } else if (out->end == MISSION_END_COMPLETADA) {
            snprintf(buf, len, "%s: viaje completado, el robot está en el piso %d.", name,
                     m->current);
        } else if (out->end == MISSION_END_CANCELADA) {
            snprintf(buf, len, "%s: viaje cancelado desde el dashboard en %s. Piso actual: %d.",
                     name, mission_state_name(out->end_state), m->current);
        } else if (out->end == MISSION_END_TIEMPO) {
            snprintf(buf, len, "%s: viaje abortado, %u s sin avanzar en %s. Piso actual: %d.",
                     name, timeout_s, mission_state_name(out->end_state), m->current);
        } else if (out->end == MISSION_END_BASE) {
            snprintf(buf, len, "%s: de vuelta en la base (piso 0) tras el bloqueo. El viaje al "
                     "piso %d no se ha completado: inténtalo más tarde.", name, m->trip_floor);
        } else if (out->end == MISSION_END_BLOQUEADO) {
            snprintf(buf, len, "%s: viaje abortado por bloqueo. Piso actual: %d.", name,
                     m->current);
        } else {
            snprintf(buf, len, "%s: robot en reposo en el piso %d.", name, m->current);
        }
        break;
    case MISSION_HACIA_ASCENSOR:
        snprintf(buf, len, "%s: viaje del piso %d al %d. Yendo al ascensor.", name, m->origin,
                 m->floor);
        break;
    case MISSION_EN_PUERTA:
        snprintf(buf, len, "%s: en la puerta del ascensor (etiqueta exterior). "
                 "Esperando a que la puerta esté cerrada para llamarlo.", name);
        break;
    case MISSION_ESPERANDO_ASCENSOR:
        snprintf(buf, len, "%s: ascensor llamado, esperando a que abra la puerta.", name);
        break;
    case MISSION_INSPECCION:
        snprintf(buf, len, "%s: puerta abierta, comprobando que la cabina esté libre (%u s).",
                 name, inspect_s);
        break;
    case MISSION_CABINA_OCUPADA:
        snprintf(buf, len, "%s: cabina ocupada (intento %d de %d), reintentando en %u s.", name,
                 m->tries, m->timing.max_tries, retry_s);
        break;
    case MISSION_ENTRANDO:
        if (m->returning && m->prev == MISSION_OBSTACULO_SALIDA) {
            snprintf(buf, len, "%s: nuevo destino, piso 0 (la base). Dentro de la cabina en el "
                     "piso %d: esperando la etiqueta interior para pedir el piso 0.", name,
                     m->origin);
        } else {
            snprintf(buf, len, "%s: cabina libre, entrando en el ascensor.", name);
        }
        break;
    case MISSION_VIAJANDO: {
        const int floors = abs(m->floor - m->origin);
        char secs[16];
        format_seconds(m->travel_ms, secs, sizeof(secs));
        if (m->returning) {
            snprintf(buf, len, "%s: volviendo a la base. Bajando del piso %d al 0 (%d %s, %s)...",
                     name, m->origin, floors, floors == 1 ? "piso" : "pisos", secs);
            break;
        }
        snprintf(buf, len, "%s: dentro de la cabina (etiqueta interior). "
                 "%s del piso %d al %d (%d %s, %s)...", name,
                 m->floor > m->origin ? "Subiendo" : "Bajando", m->origin, m->floor, floors,
                 floors == 1 ? "piso" : "pisos", secs);
        break;
    }
    case MISSION_ESPERANDO_APERTURA:
        snprintf(buf, len, "%s: en el piso %d, esperando a que se abra la puerta de la cabina.",
                 name, m->floor);
        break;
    case MISSION_SALIDA:
        if (m->prev == MISSION_OBSTACULO_SALIDA) {
            snprintf(buf, len, "%s: salida despejada, saliendo de la cabina.", name);
        } else {
            snprintf(buf, len, "%s: puerta abierta, saliendo de la cabina en el piso %d.", name,
                     m->floor);
        }
        break;
    case MISSION_OBSTACULO_SALIDA:
        snprintf(buf, len, "%s: hay alguien en la salida, esperando a que se aparte.", name);
        break;
    default:
        snprintf(buf, len, "%s", name);
        break;
    }
}

bool mission_text_block(const mission_fsm_t *m, const mission_output_t *out, char *buf,
                        size_t len)
{
    char secs[16];
    if (out->block == MISSION_BLOCK_NONE) {
        if (out->try_failed <= 0) {
            if (len > 0) {
                buf[0] = '\0';
            }
            return false;
        }
        format_seconds(m->timing.block_ms, secs, sizeof(secs));
        snprintf(buf, len, "SALIDA: obstáculo durante %s, intento de salida %d de %d fallido.",
                 secs, out->try_failed, m->timing.max_tries);
        return true;
    }
    const char *what = out->block_exiting ? "salir de la cabina" : "entrar en el ascensor";
    if (out->block == MISSION_BLOCK_VUELTA) {
        /* m ya apunta a la vuelta: origin es el piso del bloqueo. */
        if (out->block_exiting) {
            snprintf(buf, len, "BLOQUEO: %d intentos fallidos al %s en el piso %d. Nuevo "
                     "destino: piso 0 (la base), en el ascensor.", m->timing.max_tries, what,
                     m->origin);
        } else {
            snprintf(buf, len, "BLOQUEO: %d intentos fallidos al %s en el piso %d. Viaje al piso "
                     "%d abortado; volviendo a la base (piso 0).", m->timing.max_tries, what,
                     m->origin, m->trip_floor);
        }
        return true;
    }
    const char *where = out->block_exiting ? "dentro de la cabina" : "en la puerta del ascensor";
    if (out->block_returning) {
        snprintf(buf, len, "BLOQUEO: %d intentos fallidos al %s en el piso %d, también en la "
                 "vuelta a la base. Se queda %s en el piso %d: inténtalo más tarde.",
                 m->timing.max_tries, what, m->current, where, m->current);
    } else {
        snprintf(buf, len, "BLOQUEO: %d intentos fallidos al %s en el piso 0 (la base). Viaje "
                 "abortado; se queda %s: inténtalo más tarde.", m->timing.max_tries, what, where);
    }
    return true;
}

bool mission_text_elevator(const mission_fsm_t *m, mission_elevator_t e, char *buf, size_t len)
{
    switch (e) {
    case MISSION_ELEVATOR_LLAMADA:
        snprintf(buf, len, "Robot → ascensor: petición de ascensor en el piso %d, "
                 "el robot espera en la puerta.", m->origin);
        return true;
    case MISSION_ELEVATOR_DESTINO:
        snprintf(buf, len, "Robot → ascensor: solicitud de destino, piso %d.", m->floor);
        return true;
    case MISSION_ELEVATOR_LLEGADA:
        snprintf(buf, len, "Ascensor → robot: he llegado al piso %d, abriendo puertas.", m->floor);
        return true;
    default:
        if (len > 0) {
            buf[0] = '\0';
        }
        return false;
    }
}
