#include "ui.h"

#include <stdio.h>
#include "esp_app_desc.h"

#include "display.h"

/* Textos en ASCII: la fuente de la OLED no tiene tildes ni enes. Maximo
 * DISPLAY_COLS (16) caracteres por linea; lo que sobra se corta. */
#define TITLE "Rumba Ascensor"

/* Muestra las lineas que se le pasen, sin tener que contarlas a mano. */
#define SHOW(...)                                                        \
    do {                                                                 \
        const char *const lines_[] = { __VA_ARGS__ };                    \
        display_show(lines_, (int)(sizeof(lines_) / sizeof(lines_[0]))); \
    } while (0)

void ui_show_connecting(const char *ssid)
{
    SHOW(TITLE, "", "Conectando a", ssid);
}

void ui_show_connected(const char *ssid)
{
    /* "v" + la version entera (hasta 31 caracteres); display_fit_line la corta. */
    char version[1 + sizeof(esp_app_get_description()->version)];
    snprintf(version, sizeof(version), "v%s", esp_app_get_description()->version);
    SHOW(TITLE, version, "", "WiFi:", ssid);
}

void ui_show_ap(const char *ap_ssid)
{
    SHOW(TITLE, "", "Sin WiFi. Red:", ap_ssid, "", "Abre en el movil", "192.168.4.1");
}

void ui_show_status(const char *state, const char *detail1, const char *detail2)
{
    SHOW(TITLE, "", "Estado:", state, "", detail1, detail2);
}
