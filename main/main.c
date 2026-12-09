/*
 * Rumba Ascensor - SBC: coordinacion segura entre robots y ascensores (ver
 * "Anteproyecto SBC25_M09.pdf"). Base: WiFi, pantalla de estado, envio a
 * ThingsBoard y actualizacion OTA del firmware gestionada desde ThingsBoard.
 * El ESP32 esta siempre despierto: tiene que atender ordenes en cualquier
 * momento.
 *
 * WiFi: al arrancar se leen SSID/contrasena de un fichero
 * de configuracion en texto plano (/spiffs/wifi.txt). Si se conecta, el ESP32
 * queda en modo cliente. Si no hay credenciales o no consigue conectarse, arranca como
 * punto de acceso "espXXXX" con un portal web (http://192.168.4.1/) que
 * escanea las redes, deja elegir una e introducir su contrasena; se guarda en
 * el fichero y el ESP32 se reinicia para conectarse con ella.
 *
 * Pantalla (display.c, ui.c): muestra en cada momento si esta conectando,
 * conectado o en modo AP (y a que red conectarse).
 *
 * Zumbador (buzzer.c, buzzer_pattern.c): avisos sonoros con patrones de
 * pitidos, en su propia tarea. Se prueban con el RPC "buzzer" (tb_rpc.c).
 *
 * Sensor de obstaculos FC-51 (ir_sensor.c, ir_debounce.c): lectura con
 * antirrebote en su propia tarea; cada cambio va a la telemetria
 * ("obstaculo") y al log.
 *
 * Lector RFID RC522 (rfid.c, rfid_tags.c): las dos primeras etiquetas
 * distintas se guardan en la NVS como EXTERIOR e INTERIOR; cada lectura va a
 * la telemetria ("etiqueta", "uid"), a la OLED y al log. El RPC "rfidReset"
 * las olvida.
 *
 * Mision (mission.c, mission_fsm.c): maquina de estados que lleva al robot
 * por el ascensor de piso en piso con el FC-51 y las etiquetas. Se ordena
 * desde el dashboard (RPC "iniciar", "irPiso", "pausa", "cancelar") y cada
 * cambio de estado sale como aviso a Telegram (notify.c, a traves de una
 * rule chain de ThingsBoard).
 *
 * Ahorro de energia (power.c): CPU con DFS (baja a 80 MHz sin carga) y WiFi
 * en modem sleep siempre; tras un rato sin ordenes en reposo, modo ahorro:
 * OLED y lector RFID apagados, FC-51 sin leer y telemetria mas espaciada.
 * Lo decide la mision; cualquier orden del dashboard lo quita.
 *
 * Telemetria (telemetry.c, tb_http.c): cada modulo deja sus datos con
 * telemetry_set_*() y la tarea tb_http los envia todos juntos cada periodo.
 *
 * ThingsBoard -> ESP32: el periodo de envio se cambia en caliente con el
 * atributo compartido "periodo_s" del device (tb_attr.c).
 *
 * OTA al arrancar (ota.c): con la WiFi conectada y antes de lanzar nada mas,
 * se pregunta a ThingsBoard si hay un firmware asignado distinto del actual;
 * si lo hay, se descarga, se instala y se reinicia.
 * OTA programada: la misma comprobacion a diario a la hora_ota de firmware.txt,
 * sin reiniciar (tarea ota_sched). La hora llega por SNTP (time_sync.c), que
 * se arranca al conectar.
 * OTA bajo demanda: la misma comprobacion al pulsar el boton del dashboard, que
 * manda el RPC "checkFirmware" (tb_rpc.c).
 * Verificacion: al arrancar se manda a ThingsBoard la version instalada y el
 * resultado de la ultima actualizacion; durante una, su estado (ota.c).
 */
#include "esp_log.h"
#include "nvs_flash.h"

#include "buzzer.h"
#include "cred_store.h"
#include "display.h"
#include "ir_sensor.h"
#include "mission.h"
#include "notify.h"
#include "ota.h"
#include "power.h"
#include "rfid.h"
#include "tb_attr.h"
#include "tb_http.h"
#include "tb_rpc.h"
#include "time_sync.h"
#include "ui.h"
#include "web_portal.h"
#include "wifi_manager.h"

static const char *TAG = "RUMBA";

static void nvs_init(void)
{
    /* El driver WiFi necesita NVS (calibracion de la radio), aunque las
     * credenciales vivan en SPIFFS. */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

/* Todo lo que funciona con la WiFi conectada en modo cliente. */
static void start_online_tasks(void)
{
    ota_report_boot();      /* version instalada y resultado de la ultima OTA */
    ota_check_and_update(); /* si instala una version nueva, reinicia */
    tb_http_start();
    notify_start();
    tb_attr_start();
    tb_rpc_start();
    time_sync_start(); /* si falla, ota_sched lo reintenta */
    ota_schedule_start();
}

void app_main(void)
{
    nvs_init();
    power_init();
    ota_init();
    ota_log_version();
    display_init();
    buzzer_init();
    ir_sensor_init();
    rfid_init();
    mission_init();
    cred_store_mount(); /* si falla, simplemente no habra credenciales -> AP */
    wifi_manager_init();

    char ssid[CRED_SSID_MAX];
    char pass[CRED_PASS_MAX];

    if (cred_store_load(ssid, pass)) {
        ESP_LOGI(TAG, "Credenciales del fichero: SSID=\"%s\"", ssid);
        ui_show_connecting(ssid);
        if (wifi_manager_connect_sta(ssid, pass)) {
            ESP_LOGI(TAG, "Modo CLIENTE (STA) conectado a \"%s\"", ssid);
            ui_show_connected(ssid);
            power_wifi_start();
            start_online_tasks();
            return;
        }
    } else {
        ESP_LOGW(TAG, "Sin credenciales en el fichero de configuracion");
    }

    char ap_ssid[CRED_SSID_MAX];
    wifi_manager_start_ap(ap_ssid, sizeof(ap_ssid));
    web_portal_start(ap_ssid);
    ui_show_ap(ap_ssid);
    ESP_LOGI(TAG, "Modo SERVIDOR (AP): conectate a \"%s\" y abre http://192.168.4.1/", ap_ssid);
}
