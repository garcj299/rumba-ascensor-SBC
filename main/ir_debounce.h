/*
 * Antirrebote de una entrada digital: un cambio solo cuenta cuando la
 * lectura nueva se repite IR_DEBOUNCE_SAMPLES veces seguidas. Lo necesita el
 * FC-51: con un objeto justo en el limite de distancia, su comparador puede
 * saltar varias veces entre alto y bajo.
 *
 * Sin dependencias del ESP32: se prueba en el PC.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Lecturas iguales seguidas para dar por bueno un cambio. Con una lectura
 * cada 20 ms, un cambio tarda 60 ms en contar. */
#define IR_DEBOUNCE_SAMPLES 3

typedef struct {
    bool stable;   /* ultimo valor dado por bueno */
    uint8_t count; /* lecturas seguidas distintas de stable */
} ir_debounce_t;

/* Empieza con initial como valor estable. */
void ir_debounce_init(ir_debounce_t *d, bool initial);

/* Anade una lectura. Devuelve true si con ella cambia el valor estable (el
 * nuevo queda en d->stable). */
bool ir_debounce_update(ir_debounce_t *d, bool raw);
