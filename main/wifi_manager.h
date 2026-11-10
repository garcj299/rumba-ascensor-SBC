/*
 * Gestion de la radio WiFi: modo cliente (STA), punto de acceso (AP) y
 * escaneo de redes.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_wifi_types.h"

/* Inicializa netif, bucle de eventos y driver WiFi (sin arrancar la radio). */
void wifi_manager_init(void);

/*
 * Intenta conectarse como cliente y ESPERA el resultado (IP obtenida o
 * reintentos agotados). Devuelve true si hay conexion.
 */
bool wifi_manager_connect_sta(const char *ssid, const char *pass);

/* Desconecta y apaga la radio sin reconectar (antes de un deep sleep). */
void wifi_manager_stop(void);

/*
 * Arranca el punto de acceso abierto "espXXXX" (XXXX = ultimos 2 bytes de la
 * MAC del AP). Se usa modo APSTA para que la interfaz STA pueda seguir
 * escaneando redes mientras el AP sirve el portal.
 * Escribe el SSID del AP en ap_ssid.
 */
void wifi_manager_start_ap(char *ap_ssid, size_t len);

/*
 * Escaneo bloqueante (~2 s). Rellena hasta max registros y devuelve cuantos.
 */
int wifi_manager_scan(wifi_ap_record_t *records, int max);
