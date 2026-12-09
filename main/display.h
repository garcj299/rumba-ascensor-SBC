/*
 * Pantalla OLED SSD1306 (I2C, 128x64): 8 filas de 16 caracteres.
 *
 * Este modulo es el unico que toca la pantalla. Los demas le pasan lineas de
 * texto, desde cualquier tarea; las pantallas concretas estan en ui.c. Con
 * RUMBA_USE_OLED desactivado (menuconfig) no hace nada.
 */
#pragma once

#include <stdbool.h>

#define DISPLAY_ROWS 8
#define DISPLAY_COLS 16

/* Arranca el bus I2C y la pantalla y la deja en blanco. Una sola vez, al
 * principio de app_main. */
void display_init(void);

/* Muestra lines[0..n-1] en las filas 0..n-1 y deja en blanco el resto (una
 * linea NULL tambien sale en blanco). Cada linea se ajusta con
 * display_fit_line(). Antes de display_init() no hace nada. */
void display_show(const char *const lines[], int n);

/* Enciende o apaga la pantalla (modo ahorro). Apagada, el SSD1306 queda en
 * reposo (unos uA): display_show() sigue escribiendo en su memoria y se ve al
 * encenderla. Antes de display_init() no hace nada. */
void display_set_on(bool on);

/* Ajusta in (NULL = vacia) a una fila: corta a DISPLAY_COLS caracteres,
 * rellena con espacios y termina en '\0'. La fuente solo tiene ASCII
 * imprimible: cada caracter UTF-8 (n, tildes...) sale como un '?', igual que
 * los de control. Asi nunca se lee fuera de la tabla de la fuente. */
static inline void display_fit_line(char out[DISPLAY_COLS + 1], const char *in)
{
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)(in ? in : ""); *p && n < DISPLAY_COLS; p++) {
        if (*p >= 0x80 && *p < 0xC0) {
            continue; /* resto de un caracter UTF-8: su '?' ya esta puesto */
        }
        out[n++] = (*p >= 0x20 && *p < 0x7F) ? (char)*p : '?';
    }
    while (n < DISPLAY_COLS) {
        out[n++] = ' ';
    }
    out[n] = '\0';
}
