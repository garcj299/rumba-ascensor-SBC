#include "wifi_manager.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

#define STA_MAX_RETRY       4                      /* reintentos tras el 1er intento */
#define STA_CONNECT_TIMEOUT pdMS_TO_TICKS(30000)   /* red inexistente ~ 3 s/intento */

#define AP_CHANNEL        1
#define AP_MAX_CLIENTS    4

/* Con el pais por defecto ("01", world safe mode) el ESP32 solo usa los
 * canales 1-11, y los hotspots de movil en Europa se ponen a menudo en el 12
 * o el 13: no aparecian en el escaneo. "ES" habilita los canales 1-13. */
#define WIFI_COUNTRY      "ES"

static const char *TAG = "WIFI";

static EventGroupHandle_t s_wifi_events;
static int s_retry;
/* true mientras wifi_manager_connect_sta() espera: habilita los reintentos. */
static volatile bool s_sta_connecting;
/* true una vez conectado en modo cliente: si se cae la red, se reconecta. */
static volatile bool s_sta_keep_alive;

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_sta_connecting) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = data;
        ESP_LOGW(TAG, "STA desconectada (motivo %d)", ev->reason);

        if (s_sta_keep_alive) {
            esp_wifi_connect();
        } else if (s_sta_connecting) {
            if (s_retry < STA_MAX_RETRY) {
                s_retry++;
                ESP_LOGI(TAG, "Reintentando conexion (%d/%d)...", s_retry, STA_MAX_RETRY);
                esp_wifi_connect();
            } else {
                xEventGroupSetBits(s_wifi_events, WIFI_FAIL_BIT);
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        ESP_LOGI(TAG, "Conectado. IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        s_retry = 0;
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *ev = data;
        ESP_LOGI(TAG, "Cliente " MACSTR " conectado al AP", MAC2STR(ev->mac));
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *ev = data;
        ESP_LOGI(TAG, "Cliente " MACSTR " desconectado del AP", MAC2STR(ev->mac));
    }
}

void wifi_manager_init(void)
{
    s_wifi_events = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    /* La fuente de verdad es el fichero de SPIFFS: que el driver no guarde
     * por su cuenta una segunda copia de las credenciales en NVS. */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_country_code(WIFI_COUNTRY, true));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));
}

bool wifi_manager_connect_sta(const char *ssid, const char *pass)
{
    wifi_config_t cfg = { 0 };
    strlcpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password));
    /* Con authmode OPEN (valor por defecto) el driver sube el umbral a WPA2
     * si la contrasena tiene >= 8 caracteres, y acepta redes abiertas si
     * esta vacia. */
    cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;

    ESP_LOGI(TAG, "Conectando a \"%s\"...", ssid);
    s_retry = 0;
    s_sta_connecting = true;
    xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start()); /* -> WIFI_EVENT_STA_START -> connect */

    EventBits_t bits = xEventGroupWaitBits(s_wifi_events,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdTRUE, pdFALSE, STA_CONNECT_TIMEOUT);
    s_sta_connecting = false;

    if (bits & WIFI_CONNECTED_BIT) {
        s_sta_keep_alive = true;
        return true;
    }

    ESP_LOGW(TAG, "No se pudo conectar a \"%s\"%s", ssid,
             (bits & WIFI_FAIL_BIT) ? "" : " (timeout)");
    esp_wifi_disconnect();
    esp_wifi_stop();
    return false;
}

void wifi_manager_stop(void)
{
    s_sta_keep_alive = false; /* que el evento de desconexion no reconecte */
    esp_wifi_disconnect();
    esp_wifi_stop();
}

void wifi_manager_start_ap(char *ap_ssid, size_t len)
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    snprintf(ap_ssid, len, "esp%02X%02X", mac[4], mac[5]);

    wifi_config_t cfg = {
        .ap = {
            .channel = AP_CHANNEL,
            .max_connection = AP_MAX_CLIENTS,
            .authmode = WIFI_AUTH_OPEN, /* abierto: basta con elegirlo en el movil */
        },
    };
    strlcpy((char *)cfg.ap.ssid, ap_ssid, sizeof(cfg.ap.ssid));
    cfg.ap.ssid_len = strlen(ap_ssid);

    s_sta_connecting = false;
    s_sta_keep_alive = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Punto de acceso \"%s\" activo (abierto, canal %d). Portal: http://192.168.4.1/",
             ap_ssid, AP_CHANNEL);
}

int wifi_manager_scan(wifi_ap_record_t *records, int max)
{
    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Fallo al escanear (%s)", esp_err_to_name(err));
        return 0;
    }

    uint16_t n = max;
    err = esp_wifi_scan_get_ap_records(&n, records);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Fallo al leer el escaneo (%s)", esp_err_to_name(err));
        return 0;
    }
    ESP_LOGI(TAG, "Escaneo: %u redes", n);
    for (int i = 0; i < n; i++) {
        ESP_LOGI(TAG, "  %-32s canal %2d  %4d dBm", (const char *)records[i].ssid,
                 records[i].primary, records[i].rssi);
    }
    return n;
}
