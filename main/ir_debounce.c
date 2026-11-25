#include "ir_debounce.h"

void ir_debounce_init(ir_debounce_t *d, bool initial)
{
    d->stable = initial;
    d->count = 0;
}

bool ir_debounce_update(ir_debounce_t *d, bool raw)
{
    if (raw == d->stable) {
        d->count = 0; /* un rebote: se vuelve a empezar a contar */
        return false;
    }
    if (++d->count < IR_DEBOUNCE_SAMPLES) {
        return false;
    }
    d->stable = raw;
    d->count = 0;
    return true;
}
