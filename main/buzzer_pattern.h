/*
 * Patrones del zumbador: la forma de sonar de cada aviso. El zumbador es
 * activo (tono fijo de ~400 Hz) y solo se enciende o se apaga, asi que un
 * patron es una lista de duraciones: encendido, apagado, encendido...
 *
 * Sin dependencias del ESP32: se prueba en el PC.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* El datasheet da 50 ms de respuesta: un paso mas corto puede no oirse. */
#define BUZZER_MIN_STEP_MS 100

/* Pasos como maximo por patron, contando el 0 que lo termina. */
#define BUZZER_MAX_STEPS 16

typedef enum {
    BUZZER_AVISO,     /* 1 pitido corto: orden recibida */
    BUZZER_ENTRADA,   /* 2 cortos: etiqueta leida, entra en la cabina */
    BUZZER_OBSTACULO, /* 5 rapidos: algo bloquea la salida */
    BUZZER_ERROR,     /* 1 largo: algo ha fallado */
    BUZZER_COUNT
} buzzer_pattern_t;

/* Duraciones en ms, alternando encendido/apagado y empezando por encendido,
 * terminadas en 0. NULL si p no es un patron. */
const uint16_t *buzzer_pattern_steps(buzzer_pattern_t p);

/* Lo que dura el patron entero, en ms (suma de sus pasos); 0 si p no es un
 * patron. */
uint32_t buzzer_pattern_duration_ms(buzzer_pattern_t p);

/* Nombre del patron ("aviso", "entrada"...); NULL si p no es un patron. */
const char *buzzer_pattern_name(buzzer_pattern_t p);

/* Patron por su nombre, sin distinguir mayusculas. false si no existe. */
bool buzzer_pattern_parse(const char *name, buzzer_pattern_t *out);
