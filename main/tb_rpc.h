/*
 * RPC de ThingsBoard -> ESP32 por HTTP, sin MQTT:
 *   Long polling:  GET /api/v1/<token>/rpc?timeout=20000
 *                  -> 200 {"id":7,"method":"checkFirmware","params":{}} si llega una orden,
 *                     408 si no llega ninguna en ese tiempo
 *   Respuesta:     POST /api/v1/<token>/rpc/7   {"result":"comprobando"}
 * La orden "checkFirmware" la manda el boton "Comprobar firmware" del dashboard
 * (RPC Button de dos vias) y lanza la misma comprobacion OTA que al arrancar.
 * La orden "buzzer" la manda el boton "Probar zumbador": con params {} hace
 * sonar todos los patrones del zumbador seguidos, mostrando cada uno en la
 * OLED; con {"patron":"aviso"}, solo ese.
 */
#pragma once

/* Lanza la tarea que espera ordenes RPC de ThingsBoard. Llamar con la WiFi
 * conectada en modo cliente, despues de la comprobacion OTA del arranque. */
void tb_rpc_start(void);
