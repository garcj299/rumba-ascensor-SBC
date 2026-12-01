/*
 * Las dos etiquetas del ascensor (puerta exterior e interior de la cabina) y
 * como se reconocen por su UID.
 *
 * Se aprenden solas: mientras falte alguna, la primera etiqueta distinta que
 * se lea pasa a ser la EXTERIOR y la segunda, la INTERIOR. Con las dos ya
 * guardadas, cualquier otra es DESCONOCIDA. Para volver a aprenderlas,
 * rfid_tags_forget().
 *
 * Sin dependencias del ESP32: se prueba en el PC. Guardarlas en la flash es
 * cosa de rfid.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Un UID ISO 14443A tiene 4, 7 o 10 bytes. */
#define RFID_UID_MAX 10

/* Texto de un UID con separadores, "04:A3:1F:72" (con el '\0'). */
#define RFID_UID_STR_LEN (RFID_UID_MAX * 3)

typedef struct {
    uint8_t len; /* 0 = sin UID */
    uint8_t bytes[RFID_UID_MAX];
} rfid_uid_t;

typedef enum {
    RFID_TAG_DESCONOCIDA = 0,
    RFID_TAG_EXTERIOR,
    RFID_TAG_INTERIOR,
    RFID_TAG_COUNT
} rfid_tag_t;

typedef struct {
    rfid_uid_t uid[RFID_TAG_COUNT]; /* el hueco DESCONOCIDA no se usa */
} rfid_tags_t;

/* Sin ninguna etiqueta guardada. */
void rfid_tags_forget(rfid_tags_t *t);

/* true si la etiqueta tag ya tiene UID. */
bool rfid_tags_known(const rfid_tags_t *t, rfid_tag_t tag);

/* Que etiqueta es uid. Si no es ninguna de las guardadas y falta alguna, la
 * aprende (primero EXTERIOR, luego INTERIOR), la devuelve y pone *learned a
 * true; si no, *learned queda a false. Un UID vacio o demasiado largo es
 * siempre DESCONOCIDA y no se aprende. */
rfid_tag_t rfid_tags_identify(rfid_tags_t *t, const rfid_uid_t *uid, bool *learned);

/* "EXTERIOR", "INTERIOR" o "DESCONOCIDA". */
const char *rfid_tag_name(rfid_tag_t tag);

bool rfid_uid_equal(const rfid_uid_t *a, const rfid_uid_t *b);

/* Escribe uid en buf en hexadecimal, con sep entre bytes ('\0' = sin
 * separador): "04:A3:1F:72" o "04A31F72". Devuelve false (y buf vacio) si no
 * cabe en len bytes. */
bool rfid_uid_to_str(const rfid_uid_t *uid, char sep, char *buf, size_t len);
