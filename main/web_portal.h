/*
 * Portal web de configuracion (modo AP): escanea las redes, deja elegir una,
 * pide la contrasena y la guarda en el fichero de configuracion.
 */
#pragma once

/* Arranca el servidor HTTP en el puerto 80. ap_ssid solo se usa para textos. */
void web_portal_start(const char *ap_ssid);
