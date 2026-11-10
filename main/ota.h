/*
 * Actualizacion OTA del firmware desde el repositorio OTA de ThingsBoard, por
 * HTTP (sin TLS ni MQTT), con la device API:
 *   ThingsBoard pone en el device los atributos compartidos del paquete
 *   asignado:  GET /api/v1/<token>/attributes?sharedKeys=fw_title,fw_version,fw_size
 *              -> {"shared":{"fw_title":"rumba_ascensor","fw_version":"1.0.1","fw_size":987504}}
 *   Si fw_version es distinta de la version propia, se descarga:
 *              GET /api/v1/<token>/firmware?title=<fw_title>&version=<fw_version>
 * La version propia sale de firmware.txt (version=, en la raiz del proyecto) al
 * compilar.
 */
#pragma once

#include <stdbool.h>

/* Prepara el mutex de ota_check_and_update(). Llamar una vez al principio de
 * app_main, antes de cualquier comprobacion. */
void ota_init(void);

/* Escribe en el log el proyecto, la version y la ranura en ejecucion. */
void ota_log_version(void);

/* Manda a ThingsBoard la version instalada (current_fw_title,
 * current_fw_version) y, si se viene de una actualizacion, su resultado:
 * fw_state UPDATED si ha arrancado la version instalada, o FAILED con fw_error
 * si no. Llamar al arrancar, con la WiFi conectada en modo cliente y antes de
 * ota_check_and_update(). */
void ota_report_boot(void);

/* Comprueba en ThingsBoard si hay un firmware asignado distinto del actual y,
 * si lo hay, lo descarga, lo instala en la otra ranura y reinicia (no vuelve).
 * Si no hay nada nuevo o algo falla, vuelve y el firmware actual sigue
 * intacto. Mientras instala, informa a ThingsBoard con fw_state (DOWNLOADING,
 * DOWNLOADED, VERIFIED, UPDATING, o FAILED con fw_error). Devuelve true si
 * la comprobacion se completo (ya tiene la version asignada, o no hay
 * ninguna) y false si algo fallo (sin respuesta de ThingsBoard, descarga,
 * imagen no valida...): se puede reintentar. Varias
 * tareas pueden llamarla: una llamada espera a que acabe la anterior.
 * Necesita la WiFi conectada en modo cliente. */
bool ota_check_and_update(void);

/* Lanza la tarea que espera a tener hora (time_sync.h) y, a
 * diario a la hora de firmware.txt (hora_ota, hora de Madrid), llama a
 * ota_check_and_update() sin reiniciar; si falla, la reintenta unas veces ese
 * dia. Llamar con la WiFi conectada en modo cliente, despues de
 * time_sync_start() y de la comprobacion del arranque. */
void ota_schedule_start(void);
