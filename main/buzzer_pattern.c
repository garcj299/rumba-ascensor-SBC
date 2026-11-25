#include "buzzer_pattern.h"

#include <stddef.h>
#include <strings.h>

typedef struct {
    const char *name;
    uint16_t steps[BUZZER_MAX_STEPS]; /* lo que no se escribe queda a 0 */
} pattern_t;

/* Para cambiar como suena un aviso, solo hay que tocar esta tabla. */
static const pattern_t s_patterns[BUZZER_COUNT] = {
    [BUZZER_AVISO]     = { "aviso",     { 150 } },
    [BUZZER_ENTRADA]   = { "entrada",   { 150, 150, 150 } },
    [BUZZER_OBSTACULO] = { "obstaculo", { 100, 100, 100, 100, 100, 100, 100, 100, 100 } },
    [BUZZER_ERROR]     = { "error",     { 1000 } },
};

const uint16_t *buzzer_pattern_steps(buzzer_pattern_t p)
{
    return (unsigned)p < BUZZER_COUNT ? s_patterns[p].steps : NULL;
}

uint32_t buzzer_pattern_duration_ms(buzzer_pattern_t p)
{
    const uint16_t *steps = buzzer_pattern_steps(p);
    uint32_t total = 0;
    for (int i = 0; steps && i < BUZZER_MAX_STEPS && steps[i]; i++) {
        total += steps[i];
    }
    return total;
}

const char *buzzer_pattern_name(buzzer_pattern_t p)
{
    return (unsigned)p < BUZZER_COUNT ? s_patterns[p].name : NULL;
}

bool buzzer_pattern_parse(const char *name, buzzer_pattern_t *out)
{
    if (!name) {
        return false;
    }
    for (int i = 0; i < BUZZER_COUNT; i++) {
        if (strcasecmp(name, s_patterns[i].name) == 0) {
            *out = (buzzer_pattern_t)i;
            return true;
        }
    }
    return false;
}
