/*
 * Pantallas de estado de la OLED. Cada una es una funcion que arma sus lineas
 * y se las pasa a display_show(): para anadir o cambiar una pantalla solo se
 * toca ui.c. Se pueden llamar desde cualquier tarea.
 */
#pragma once

/* Arrancando: intentando conectar a la red ssid. */
void ui_show_connecting(const char *ssid);

/* Conectado en modo cliente a la red ssid; muestra la version del firmware. */
void ui_show_connected(const char *ssid);

/* Sin WiFi: punto de acceso ap_ssid con el portal en http://192.168.4.1/. */
void ui_show_ap(const char *ap_ssid);

/* Pantalla de estado generica: el estado en grande (una linea) y hasta dos
 * lineas de detalle (NULL = en blanco). */
void ui_show_status(const char *state, const char *detail1, const char *detail2);
