#include "tb_http.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include "ldr_monitor.h"

#define TB_TELEMETRY_URL TB_API_URL "/telemetry"

static const char *TAG = "TB_HTTP";

/* Periodo de envio en segundos; lo cambia tb_attr desde otra tarea. */
static volatile int s_period_s = CONFIG_TB_PERIOD_S;
static TaskHandle_t s_task;

bool tb_http_send_telemetry(const char *json)
{
    esp_http_client_config_t cfg = {
        .url = TB_TELEMETRY_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json, strlen(json));

    esp_err_t err = esp_http_client_perform(client);
    bool ok = false;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Fallo al enviar %s (%s)", json, esp_err_to_name(err));
    } else if (esp_http_client_get_status_code(client) != 200) {
        /* 401 = token incorrecto o servidor equivocado. */
        ESP_LOGW(TAG, "ThingsBoard respondio HTTP %d",
                 esp_http_client_get_status_code(client));
    } else {
        ESP_LOGI(TAG, "Enviado %s", json);
        ok = true;
    }
    esp_http_client_cleanup(client);
    return ok;
}

bool tb_http_send(int luz, int period_s)
{
    /* periodo_actual: confirma en ThingsBoard el periodo que se esta usando. */
    char json[48];
    snprintf(json, sizeof(json), "{\"luz\":%d,\"periodo_actual\":%d}", luz, period_s);
    return tb_http_send_telemetry(json);
}

static void tb_http_task(void *arg)
{
    while (1) {
        /* Espera un periodo, o menos si tb_http_set_period() nos despierta:
         * asi el periodo nuevo se aplica (y se confirma) en el acto. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_period_s * 1000));
        int luz = ldr_monitor_get_percent(); /* 0-100 */
        if (luz < 0) {
            continue; /* todavia no hay ninguna lectura de la LDR */
        }
        tb_http_send(luz, s_period_s);
    }
}

void tb_http_start(void)
{
    xTaskCreate(tb_http_task, "tb_http", 4096, NULL, 5, &s_task);
}

bool tb_http_set_period(int seconds)
{
    if (seconds < TB_PERIOD_MIN_S || seconds > TB_PERIOD_MAX_S) {
        return false;
    }
    if (seconds != s_period_s) {
        s_period_s = seconds;
        ESP_LOGI(TAG, "Periodo cambiado a %d s", seconds);
        if (s_task) {
            xTaskNotifyGive(s_task);
        }
    }
    return true;
}
