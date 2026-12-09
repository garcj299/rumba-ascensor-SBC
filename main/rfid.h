/*
 * Lector RFID RC522 (MFRC522) por SPI, con la libreria abobija/rc522.
 *
 * Las dos primeras etiquetas distintas que se acerquen quedan guardadas en
 * la NVS: la primera como EXTERIOR y la segunda como INTERIOR (ver
 * rfid_tags.h). Siguen guardadas tras reiniciar o grabar otro firmware, hasta
 * llamar a rfid_forget() (RPC "rfidReset").
 *
 * En cada lectura: UID y etiqueta en el log y en la OLED, claves "etiqueta" y
 * "uid" en la telemetria (enviadas al momento) y un pitido: "entrada" si la
 * acaba de aprender, "aviso" si la conoce y "error" si es desconocida. Con
 * RUMBA_USE_RFID desactivado no hace nada.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "rfid_tags.h"

/* Carga las etiquetas guardadas y arranca el lector. Una sola vez, al
 * principio de app_main y despues de iniciar la NVS. Si el lector no
 * responde, avisa en el log y se sigue sin el. */
void rfid_init(void);

/* La ultima etiqueta leida (DESCONOCIDA si aun no se ha leido ninguna). Se
 * puede llamar desde cualquier tarea. */
rfid_tag_t rfid_last_tag(void);

/* Para quien quiera enterarse de cada lectura (la mision): true si ha habido
 * una lectura nueva desde la que indica *seq (empezar con 0); entonces deja
 * en *tag cual fue y actualiza *seq. Se avisa despues de que rfid haya puesto
 * su pantalla y su pitido. Se puede llamar desde cualquier tarea. */
bool rfid_poll(uint32_t *seq, rfid_tag_t *tag);

/* Borra las dos etiquetas guardadas: las dos siguientes que se lean seran
 * las nuevas EXTERIOR e INTERIOR. */
void rfid_forget(void);

/* Modo ahorro: con false para el lector y lo deja en hard power-down (pin
 * RST a nivel bajo: unos 5 uA segun el datasheet, sin campo de RF); con true
 * lo vuelve a arrancar desde cero. Lo hace la tarea rfid, sin bloquear a
 * quien llama. Con RUMBA_RFID_RST_GPIO a -1 solo deja de buscar etiquetas (la
 * antena sigue encendida). */
void rfid_set_active(bool active);
