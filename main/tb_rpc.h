/*
 * RPC de ThingsBoard -> ESP32 por HTTP, sin MQTT:
 *   Long polling:  GET /api/v1/<token>/rpc?timeout=20000
 *                  -> 200 {"id":7,"method":"checkFirmware","params":{}} si llega una orden,
 *                     408 si no llega ninguna en ese tiempo
 *   Respuesta:     POST /api/v1/<token>/rpc/7   {"result":"comprobando"}
 * La orden "checkFirmware" la manda el boton "Comprobar firmware" del dashboard
 * (RPC Button de dos vias) y lanza la misma comprobacion OTA que al arrancar.
 */
#pragma once

/* Lanza la tarea que espera ordenes RPC de ThingsBoard. Solo en modo continuo:
 * con deep sleep el ESP32 no escucha. Llamar con la WiFi conectada en modo
 * cliente, despues de la comprobacion OTA del arranque. */
void tb_rpc_start(void);
