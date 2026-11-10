/*
 * Fichero de configuracion WiFi en texto plano sobre SPIFFS.
 *
 * Formato de /spiffs/wifi.txt (una clave=valor por linea, '#' = comentario):
 *     ssid=MiRed
 *     password=MiContrasena
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#define CRED_SSID_MAX 33 /* 32 caracteres + '\0' (limite 802.11) */
#define CRED_PASS_MAX 65 /* 64 caracteres + '\0' (limite WPA2)    */

/* Monta la particion SPIFFS "storage" en /spiffs. */
esp_err_t cred_store_mount(void);

/* Lee SSID/contrasena del fichero. Devuelve false si no existe o no hay SSID. */
bool cred_store_load(char ssid[CRED_SSID_MAX], char pass[CRED_PASS_MAX]);

/* Sobrescribe el fichero con unas credenciales nuevas. */
esp_err_t cred_store_save(const char *ssid, const char *pass);
