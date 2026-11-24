#include "telemetry.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* En el ESP32 la tabla la tocan varias tareas. Basta un spinlock: dentro solo
 * se copian unos bytes, y el JSON se arma fuera, sobre una copia. Fuera de
 * ESP-IDF (pruebas en el PC) no hay tareas. */
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK()   portENTER_CRITICAL(&s_mux)
#define UNLOCK() portEXIT_CRITICAL(&s_mux)
#else
#define LOCK()
#define UNLOCK()
#endif

typedef enum { TYPE_INT, TYPE_BOOL, TYPE_STR } value_type_t;

typedef struct {
    char key[TELEMETRY_KEY_LEN + 1];
    value_type_t type;
    union {
        int i;
        bool b;
        char s[TELEMETRY_STR_LEN + 1];
    } v;
} entry_t;

static entry_t s_entries[TELEMETRY_MAX_KEYS];
static int s_count;

/* Letras ASCII, digitos y '_', de 1 a TELEMETRY_KEY_LEN caracteres: asi la
 * clave nunca necesita escaparse en el JSON. */
static bool key_valid(const char *key)
{
    if (!key) {
        return false;
    }
    size_t n = strlen(key);
    if (n == 0 || n > TELEMETRY_KEY_LEN) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = key[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                  || (c >= '0' && c <= '9') || c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* Guarda e: sustituye la entrada de la misma clave o la anade al final. */
static bool store(const entry_t *e)
{
    bool ok = true;
    LOCK();
    int i = 0;
    while (i < s_count && strcmp(s_entries[i].key, e->key) != 0) {
        i++;
    }
    if (i == s_count) {
        if (s_count == TELEMETRY_MAX_KEYS) {
            ok = false;
        } else {
            s_count++;
        }
    }
    if (ok) {
        s_entries[i] = *e;
    }
    UNLOCK();
    return ok;
}

bool telemetry_set_int(const char *key, int value)
{
    if (!key_valid(key)) {
        return false;
    }
    entry_t e = { .type = TYPE_INT, .v.i = value };
    strcpy(e.key, key);
    return store(&e);
}

bool telemetry_set_bool(const char *key, bool value)
{
    if (!key_valid(key)) {
        return false;
    }
    entry_t e = { .type = TYPE_BOOL, .v.b = value };
    strcpy(e.key, key);
    return store(&e);
}

bool telemetry_set_str(const char *key, const char *value)
{
    if (!key_valid(key) || !value || strlen(value) > TELEMETRY_STR_LEN) {
        return false;
    }
    entry_t e = { .type = TYPE_STR };
    strcpy(e.key, key);
    strcpy(e.v.s, value);
    return store(&e);
}

void telemetry_clear(void)
{
    LOCK();
    s_count = 0;
    UNLOCK();
}

/* Escritor acotado: va anadiendo a buf y se marca como desbordado en cuanto
 * algo no cabe; a partir de ahi no escribe nada mas. */
typedef struct {
    char *buf;
    size_t len;
    size_t pos;
    bool overflow;
} writer_t;

static void put(writer_t *w, const char *fmt, ...)
{
    if (w->overflow) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(w->buf + w->pos, w->len - w->pos, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= w->len - w->pos) {
        w->overflow = true;
        return;
    }
    w->pos += (size_t)n;
}

/* Texto JSON entre comillas: escapa comillas, barras y caracteres de
 * control. El resto (UTF-8 incluido) va tal cual. */
static void put_str(writer_t *w, const char *s)
{
    put(w, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            put(w, "\\%c", c);
        } else if (c < 0x20) {
            put(w, "\\u%04x", c);
        } else {
            put(w, "%c", c);
        }
    }
    put(w, "\"");
}

int telemetry_to_json(char *buf, size_t len)
{
    if (len == 0) {
        return -1;
    }
    /* Copia de la tabla (menos de 1 KB) para no formatear con el lock tomado. */
    entry_t snap[TELEMETRY_MAX_KEYS];
    LOCK();
    int count = s_count;
    memcpy(snap, s_entries, (size_t)count * sizeof(entry_t));
    UNLOCK();

    writer_t w = { .buf = buf, .len = len };
    put(&w, "{");
    for (int i = 0; i < count; i++) {
        put(&w, "%s\"%s\":", i ? "," : "", snap[i].key);
        switch (snap[i].type) {
        case TYPE_INT:
            put(&w, "%d", snap[i].v.i);
            break;
        case TYPE_BOOL:
            put(&w, "%s", snap[i].v.b ? "true" : "false");
            break;
        case TYPE_STR:
            put_str(&w, snap[i].v.s);
            break;
        }
    }
    put(&w, "}");
    if (w.overflow) {
        buf[0] = '\0';
        return -1;
    }
    return (int)w.pos;
}
