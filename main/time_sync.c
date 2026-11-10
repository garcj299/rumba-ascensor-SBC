#include "time_sync.h"

#include <stdlib.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"

/* Zona horaria POSIX de Madrid: cambia sola entre horario de invierno y de verano. */
#define TZ_MADRID "CET-1CEST,M3.5.0,M10.5.0/3"

static const char *TAG = "HORA";

static bool s_started;

bool time_sync_start(void)
{
    if (s_started) {
        return true;
    }
    setenv("TZ", TZ_MADRID, 1);
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(TIME_SYNC_SERVER);
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo arrancar SNTP (%s); se reintentara", esp_err_to_name(err));
        return false;
    }
    s_started = true;
    return true;
}

bool time_sync_wait(int timeout_ms)
{
    if (!time_sync_start()) {
        vTaskDelay(pdMS_TO_TICKS(timeout_ms));
        return false;
    }
    esp_err_t err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms));
    if (err == ESP_OK) {
        return true;
    }
    if (err != ESP_ERR_TIMEOUT) {
        /* Cualquier otro error vuelve al momento, sin haber esperado. */
        vTaskDelay(pdMS_TO_TICKS(timeout_ms));
    }
    return false;
}
