/*
 * Telemetria del robot: una tabla de pares clave-valor que cualquier modulo
 * actualiza (sensores, lector, maquina de estados...) y que tb_http envia
 * entera a ThingsBoard como un solo JSON cada periodo.
 *
 * Para anadir un dato nuevo basta con llamar a telemetry_set_*() desde el
 * modulo que lo conoce: ni tb_http ni main.c cambian. Si hace falta que salga
 * ya (p. ej. un cambio de estado), despues se llama a tb_http_send_now().
 *
 * Las claves solo admiten letras ASCII, digitos y '_' ("estado",
 * "periodo_actual"). Una clave ocupa su hueco hasta reiniciar.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define TELEMETRY_MAX_KEYS 16 /* claves distintas a la vez */
#define TELEMETRY_KEY_LEN  23 /* caracteres maximos de una clave */
#define TELEMETRY_STR_LEN  31 /* caracteres maximos de un valor de texto */

/* Bytes que necesita telemetry_to_json() en el peor caso (con el '\0'): la
 * tabla llena, claves de TELEMETRY_KEY_LEN y textos de TELEMETRY_STR_LEN en
 * los que cada byte se escribe como \u00XX (6). Por entrada: coma, clave
 * entre comillas, dos puntos y valor entre comillas. Con un buffer de este
 * tamano el JSON siempre cabe. */
#define TELEMETRY_JSON_MAX \
    (2 + TELEMETRY_MAX_KEYS * (1 + (TELEMETRY_KEY_LEN + 2) + 1 + (6 * TELEMETRY_STR_LEN + 2)))

/* Guardan o actualizan el valor de key (puede cambiar de tipo). Devuelven
 * false, sin cambiar nada, si la clave no es valida, el texto es NULL o
 * demasiado largo, o la tabla esta llena. Se pueden llamar desde cualquier
 * tarea. */
bool telemetry_set_int(const char *key, int value);
bool telemetry_set_bool(const char *key, bool value);
bool telemetry_set_str(const char *key, const char *value);

/* Escribe en buf todas las claves, en el orden en que aparecieron, como un
 * objeto JSON: {"a":1,"b":true,"c":"x"}, o {} si no hay ninguna. Devuelve su
 * longitud, o -1 si no cabe en len bytes (y entonces buf queda vacio, nunca
 * con un JSON a medias). */
int telemetry_to_json(char *buf, size_t len);

/* Borra todas las claves. */
void telemetry_clear(void);
