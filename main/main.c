/*
 * Rumba Ascensor - SBC: coordinacion segura entre robots y ascensores (ver
 * "Anteproyecto SBC25_M09.pdf"). Base: WiFi, sensores y envio a ThingsBoard,
 * con actualizacion OTA del firmware gestionada desde ThingsBoard.
 *
 * WiFi: al arrancar se leen SSID/contrasena de un fichero
 * de configuracion en texto plano (/spiffs/wifi.txt). Si se conecta, el ESP32
 * queda en modo cliente. Si no hay credenciales o no consigue conectarse, arranca como
 * punto de acceso "espXXXX" con un portal web (http://192.168.4.1/) que
 * escanea las redes, deja elegir una e introducir su contrasena; se guarda en
 * el fichero y el ESP32 se reinicia para conectarse con ella.
 *
 * Sensores: solo en modo cliente se arranca la monitorizacion de la LDR (log y
 * OLED) y su envio a ThingsBoard por HTTP, normalizada a 0-100.
 *
 * ThingsBoard -> ESP32: el periodo de envio se cambia en caliente con el
 * atributo compartido "periodo_s" del device (tb_attr.c).
 *
 * Ahorro (CONFIG_RUMBA_DEEP_SLEEP, desactivado por defecto): en vez de
 * tareas continuas, cada despertar es un ciclo: WiFi -> leer periodo_s -> medir
 * la LDR una vez -> enviar -> apagar WiFi -> deep sleep hasta el siguiente periodo.
 *
 * OTA al arrancar (ota.c): con la WiFi conectada y antes de lanzar nada mas,
 * se pregunta a ThingsBoard si hay un firmware asignado distinto del actual;
 * si lo hay, se descarga, se instala y se reinicia.
 * OTA programada: la misma comprobacion a diario a la hora_ota de firmware.txt,
 * sin reiniciar (tarea ota_sched; solo en modo continuo). La hora llega por
 * SNTP (time_sync.c), que se arranca al conectar en modo continuo.
 * OTA bajo demanda: la misma comprobacion al pulsar el boton del dashboard, que
 * manda el RPC "checkFirmware" (tb_rpc.c; solo en modo continuo).
 * Verificacion: al arrancar se manda a ThingsBoard la version instalada y el
 * resultado de la ultima actualizacion; durante una, su estado (ota.c).
 */
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "cred_store.h"
#include "ldr_monitor.h"
#include "ota.h"
#include "tb_attr.h"
#include "tb_http.h"
#include "tb_rpc.h"
#include "time_sync.h"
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

#if CONFIG_RUMBA_DEEP_SLEEP
/* En memoria RTC: sobrevive al deep sleep (no a un reinicio ni a un corte de
 * corriente). Si un ciclo no puede leer periodo_s, se usa el ultimo. */
static RTC_DATA_ATTR int s_period_s = CONFIG_TB_PERIOD_S;

/* Duerme lo que falta para completar el periodo desde que desperto, para que
 * el tiempo de conexion no alargue la cadencia. No vuelve. */
static void sleep_until_next_period(void)
{
    int64_t awake_us = esp_timer_get_time();
    int64_t sleep_us = (int64_t)s_period_s * 1000000 - awake_us;
    if (sleep_us < 100000) {
        sleep_us = 100000; /* despierto mas de un periodo: dormir lo minimo */
    }
    ESP_LOGI(TAG, "Despierto %lld ms; deep sleep %lld ms (periodo %d s)",
             awake_us / 1000, sleep_us / 1000, s_period_s);
    esp_sleep_enable_timer_wakeup(sleep_us);
    esp_deep_sleep_start();
}

/* Un ciclo con la WiFi ya conectada: periodo, medida, envio y a dormir. */
static void measure_send_and_sleep(void)
{
    int period = tb_attr_fetch_period();
    if (period >= TB_PERIOD_MIN_S && period <= TB_PERIOD_MAX_S) {
        if (period != s_period_s) {
            ESP_LOGI(TAG, "Periodo cambiado a %d s", period);
            s_period_s = period;
        }
    } else if (period >= 0) {
        ESP_LOGW(TAG, "periodo_s=%d fuera de rango [%d, %d], se ignora",
                 period, TB_PERIOD_MIN_S, TB_PERIOD_MAX_S);
    }

    int luz = ldr_monitor_read_percent(); /* solo se mide cuando se va a enviar */
    tb_http_send(luz, s_period_s);

    wifi_manager_stop();
    sleep_until_next_period();
}
#endif

void app_main(void)
{
    nvs_init();
    ota_init();
    ota_log_version();
    cred_store_mount(); /* si falla, simplemente no habra credenciales -> AP */
    wifi_manager_init();

    char ssid[CRED_SSID_MAX];
    char pass[CRED_PASS_MAX];

    if (cred_store_load(ssid, pass)) {
        ESP_LOGI(TAG, "Credenciales del fichero: SSID=\"%s\"", ssid);
        if (wifi_manager_connect_sta(ssid, pass)) {
            ESP_LOGI(TAG, "Modo CLIENTE (STA) conectado a \"%s\"", ssid);
#if CONFIG_RUMBA_DEEP_SLEEP
            /* Cada despertar es un arranque: OTA solo al encender o pulsar RST. */
            if (!(esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER))) {
                ota_report_boot();
                ota_check_and_update();
            }
            measure_send_and_sleep();
#else
            ota_report_boot();      /* version instalada y resultado de la ultima OTA */
            ota_check_and_update(); /* si instala una version nueva, reinicia */
            ldr_monitor_start();
            tb_http_start();
            tb_attr_start();
            tb_rpc_start();
            time_sync_start(); /* si falla, ota_sched lo reintenta */
            ota_schedule_start();
            return;
#endif
        }
#if CONFIG_RUMBA_DEEP_SLEEP
        /* Si veniamos de un deep sleep, la red ya funcionaba: un fallo suele
         * ser un corte pasajero, asi que se reintenta en el siguiente ciclo en
         * vez de quedarse en modo AP para siempre. El portal solo sale al
         * encender o al pulsar RST. */
        if (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER)) {
            ESP_LOGW(TAG, "Sin WiFi tras deep sleep; se reintenta en el siguiente ciclo");
            sleep_until_next_period();
        }
#endif
    } else {
        ESP_LOGW(TAG, "Sin credenciales en el fichero de configuracion");
    }

    char ap_ssid[CRED_SSID_MAX];
    wifi_manager_start_ap(ap_ssid, sizeof(ap_ssid));
    web_portal_start(ap_ssid);
    ESP_LOGI(TAG, "Modo SERVIDOR (AP): conectate a \"%s\" y abre http://192.168.4.1/", ap_ssid);
}
